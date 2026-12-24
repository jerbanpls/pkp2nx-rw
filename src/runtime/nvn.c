/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/*
 * NVN as the game calls it, on the game's own threads.
 *
 * Those threads have no libnx thread state. So there are no libnx and no
 * newlib calls here, and memory is copied and set with o2n_mem*. Everything
 * that needs libnx or deko3d is done by the service thread (nvn_dk.c), which
 * o2n_gfx_run asks and post() hands work to. Of deko3d only the image layout
 * and descriptor functions are called, which call nothing else; the
 * Makefile's check of game thread symbols makes sure of it.
 *
 * NVN passes floats, so this file is compiled with floating point and must
 * not run inside the SVC gate.
 *
 * An NVN function that is not in the table at the end stops the game with
 * its name in the log when it is called (gfx.c). A command that can be
 * recorded but not replayed is an OP_UNSUPPORTED: the replay counts those and
 * logs the first.
 */

#include <deko3d.h>
#include <stdbool.h>
#include <switch/arm/counter.h>
#include <switch/kernel/svc.h>
#include <switch/result.h>
#include <stdint.h>

#include "nvn_priv.h"
#include "nvn_premap.h"
#include "o2n/blocklinear.h"
#include "o2n/codec.h"
#include "o2n/commit.h"
#include "o2n/config.h"
#include "o2n/gfx.h"
#include "o2n/fpsblock.h"
#include "o2n/log.h"
#include "o2n/nvn_cmd.h"
#include "o2n/nvn_fmt.h"
#include "o2n/nvn_state.h"
#include "o2n/nvn_vmap.h"
#include "o2n/gate.h"
#include "o2n/levelshift.h"
#include "o2n/livesize.h"
#include "o2n/pgate.h"
#include "o2n/rpace.h"
#include "o2n/util.h"

/* What the memory pools hold, for the log (service thread). */
NvnCensus g_nvn_census[NVN_CENSUS_POOLS];
/* Every object the runtime keeps for the game's NVN, by slot. */
NvnState g_nvn;
/* Mapped runs of virtual pools: counted by the service thread
   (nvn_vpool.c), read by nvnMemoryPoolFinalize. */
uint32_t g_nvn_vp_runs;

/* Clean and invalidate the CPU's lines over [addr, addr + size). Written out
   here because game threads make no libnx calls (armDCacheFlush). */
static void dcache_flush(void *addr, size_t size)
{
    uintptr_t stop = (uintptr_t)addr + size;
    __asm__ volatile("dsb ish" ::: "memory");
    for (uintptr_t line = (uintptr_t)addr & ~(uintptr_t)63; line < stop; line += 64) {
        __asm__ volatile("dc civac, %0" ::"r"(line) : "memory");
    }
    __asm__ volatile("dsb ish" ::: "memory");
}

/* Lines that are written once per place in the code, from any thread. */
#define LOG_ONCE(level, ...)                                                                       \
    do {                                                                                           \
        static bool said_;                                                                         \
        if (!__atomic_exchange_n(&said_, true, __ATOMIC_RELAXED)) {                                \
            level(__VA_ARGS__);                                                                    \
        }                                                                                          \
    } while (0)
#define ONCE(...) LOG_ONCE(O2N_ERR, __VA_ARGS__)       /* something is wrong or missing */
#define NOTE_ONCE(...) LOG_ONCE(O2N_INFO, __VA_ARGS__) /* handled, but good to know */
#define FIRST(name) LOG_ONCE(O2N_INFO, "NVN: first call of " name)
/* The same for the first `most` times. */
#define LOG_SOME(most, level, ...)                                                                 \
    do {                                                                                           \
        static uint32_t lines_;                                                                    \
        if (__atomic_fetch_add(&lines_, 1, __ATOMIC_RELAXED) < (most)) {                           \
            level(__VA_ARGS__);                                                                    \
        }                                                                                          \
    } while (0)

/* Whether event n of a kind gets a line: the first ones all do, then those at
   the powers of two. */
static bool log_due(uint64_t n, uint64_t first)
{
    return n <= first || (n & (n - 1)) == 0;
}

/* The game's thread, by its TLS address: one register read, no kernel call. */
static uint64_t tls_self(void)
{
    uint64_t tls;
    __asm__("mrs %0, tpidrro_el0" : "=r"(tls));
    return tls;
}

/* --- formats, layouts and views (nvn_dk.c uses these too) ------------------- */

/* The block of an NVN format in pixels, width << 4 | height: 4x4 for
   BC1..BC7, 1x1 for formats that are not compressed. */
static uint32_t format_block(uint32_t format)
{
    /* ASTC block sizes in NVN's order: 14 linear formats, then 14 sRGB. */
    static const uint8_t astc[14] = {0x44, 0x54, 0x55, 0x65, 0x66, 0x85, 0x86,
                                     0x88, 0xA5, 0xA6, 0xA8, 0xAA, 0xCA, 0xCC};
    if (format - 0x41u <= 0x50u - 0x41u) {
        return 0x44;
    }
    uint32_t a = format - 0x79u;
    return a < 28 ? astc[a < 14 ? a : a - 14] : 0x11;
}

void o2n_nvn_block_size(uint32_t format, uint32_t *bw, uint32_t *bh)
{
    uint32_t block = format_block(format);
    *bw = block >> 4;
    *bh = block & 0xF;
}

/* How many rows of blocks cover h pixels. */
static uint32_t block_rows(uint32_t format, uint32_t h)
{
    uint32_t bh = format_block(format) & 0xF;
    return (h + bh - 1) / bh;
}

static uint32_t at_least_one(int32_t v)
{
    return v > 0 ? (uint32_t)v : 1;
}

/* log2 of the block height, in GOBs, that NVN gives a texture tiled in 2D.
   Asset data and data the game tiles itself on the CPU is laid out with it,
   so deko3d has to be told the same one: left alone, deko3d rounds up and is
   one step higher at 6-10, 17-21, 38-42 and 81-85 block rows. NVN's rule: a
   packaged layout states it (low nibble of byte 0), any other texture gets
   the largest power of two up to 16 that fits in block rows * 1.5 / 8. Known
   from the first NVN; NVN2 is taken to do the same. MINIMAL_LAYOUT can still
   lower it to one GOB (layout_make). */
static uint32_t nvn_tile_h(const NvnTex *t)
{
    if (t->has_layout) {
        uint32_t stated = t->layout[0] & 0xF;
        return stated > DkTileSize_ThirtyTwoGobs ? DkTileSize_SixteenGobs : stated;
    }
    uint32_t sample_rows = t->samples >= 4 ? 2 : 1;
    uint32_t gobs = block_rows(t->format, at_least_one(t->height) * sample_rows) * 3 / 16;
    uint32_t log2 = 0;
    while (log2 < DkTileSize_SixteenGobs && gobs >= (2u << log2)) {
        log2++;
    }
    return log2;
}

/* The usage flags for an image of this format. NVN does not say what a
   texture is for: a game may draw into any, and the 2D engine copies window
   textures at each present. So the image gets every use its format has;
   which ones a format lacks is in deko3d's maxwell/format_traits.inc. */
static uint32_t format_usage(uint32_t dk, uint32_t target)
{
    bool rgb32 = dk >= DkImageFormat_RGB32_Float && dk <= DkImageFormat_RGB32_Sint;
    bool packed16 = dk >= DkImageFormat_RGBA4_Unorm && dk <= DkImageFormat_RGB565_Unorm;
    uint32_t usage = 0;
    if (!rgb32 && !packed16 && dk != DkImageFormat_E5BGR9_Float &&
        dk != DkImageFormat_A5BGR5_Unorm) {
        usage = DkImageFlags_UsageRender;
    }
    if (!rgb32 && target != NVN_TARGET_3D) {
        usage |= DkImageFlags_Usage2DEngine; /* deko3d has no 2D engine use of 3D images */
    }
    return usage;
}

/* How the texels of a texture lie in its storage. */
typedef enum {
    LIE_UNKNOWN, /* deko3d has no layout for it */
    LIE_ROW,     /* texels in a row at the storage offset */
    LIE_PITCH,   /* rows, the game's stride apart */
    LIE_BLOCKS,  /* blocks of GOBs */
    LIE_SLICES   /* the same as 2D slices, whose block height is known */
} TexLie;

static bool compressed_image(uint32_t image)
{
    /* One range of deko3d's list. */
    return image - DkImageFormat_RGB_BC1 <= DkImageFormat_RGBA_ASTC_12x12_sRGB - DkImageFormat_RGB_BC1;
}

static TexLie tex_lie(const NvnTex *t, uint32_t image)
{
    enum {
        SLICED = 1u << NVN_TARGET_2D | 1u << NVN_TARGET_2D_ARRAY |
                 1u << NVN_TARGET_2D_MULTISAMPLE | 1u << NVN_TARGET_2D_MULTISAMPLE_ARRAY |
                 1u << NVN_TARGET_RECTANGLE | 1u << NVN_TARGET_CUBEMAP |
                 1u << NVN_TARGET_CUBEMAP_ARRAY
    };
    if (!image || t->target > NVN_TARGET_BUFFER) {
        return LIE_UNKNOWN;
    }
    if (t->target == NVN_TARGET_BUFFER) {
        return LIE_ROW;
    }
    if (t->flags & (NVN_TEX_LINEAR | NVN_TEX_LINEAR_RENDER_TARGET)) {
        return LIE_PITCH;
    }
    return SLICED >> t->target & 1 ? LIE_SLICES : LIE_BLOCKS;
}

/* What the image may be used for, as deko3d's flags. */
static uint32_t tex_usage(const NvnTex *t, uint32_t image, TexLie lie)
{
    const bool row = lie == LIE_ROW, plain = !compressed_image(image);
    uint32_t usage = plain && !row ? format_usage(image, t->target) : 0;
    /* Games ask for IMAGE on nearly everything, compressed textures (which
       cannot be stored to) included. deko3d reads the flag in its debug
       checks only. */
    if (plain && (t->flags & NVN_TEX_IMAGE)) {
        usage |= DkImageFlags_UsageLoadStore;
    }
    if (!row && (t->flags & NVN_TEX_DISPLAY)) {
        usage |= DkImageFlags_UsagePresent;
    }
    return usage;
}

/* The size of the block in GOBs, for a texture in blocks: true if deko3d is
   told one, else it chooses. */
static bool tex_tile(const NvnTex *t, TexLie lie, DkTileSize *tile)
{
    const uint32_t stated = t->has_layout ? t->layout[0] : 0;
    const uint32_t pad = t->has_layout ? t->layout[1] & 0xF : 0;
    const bool volume = t->has_layout && t->target == NVN_TARGET_3D;
    if (volume) {
        /* For a 3D image deko3d takes the custom size as the block's depth
           and always uses a height of one GOB. */
        const uint32_t deep = stated >> 4, high = stated & 0xF;
        *tile = deep > DkTileSize_ThirtyTwoGobs ? DkTileSize_SixteenGobs : (DkTileSize)deep;
        if (high) {
            ONCE("NVN: a packaged 3D texture is laid out in blocks %u GOBs high; in deko3d "
                 "the blocks of a 3D image are one GOB high",
                 1u << high);
        }
    } else if (lie == LIE_SLICES) {
        *tile = (DkTileSize)nvn_tile_h(t);
    }
    if (pad) {
        ONCE("NVN: the width of a packaged texture is padded to %u GOBs (sparse tiles), "
             "which a deko3d layout leaves out",
             1u << pad);
    }
    return volume || lie == LIE_SLICES;
}

static DkMsMode tex_ms_mode(const NvnTex *t)
{
    int32_t mode = DkMsMode_1x; /* each step is twice the samples */
    while (mode < DkMsMode_8x && t->samples >= 2 << mode) {
        mode++;
    }
    return (DkMsMode)mode;
}

/* The whole texture, as deko3d is asked for it. False: it cannot be made. */
static bool maker_fill(const NvnTex *t, uint32_t image, TexLie lie, DkImageLayoutMaker *m)
{
    dkImageLayoutMakerDefaults(m, g_nvn.dev);
    m->format = (DkImageFormat)image;
    m->flags = tex_usage(t, image, lie);
    m->dimensions[0] = at_least_one(t->width);
    if (lie == LIE_ROW) { /* no levels or samples; dk_image.cpp aligns it to one texel */
        m->type = DkImageType_Buffer;
        m->msMode = DkMsMode_1x;
        m->dimensions[1] = m->dimensions[2] = m->mipLevels = 1;
        return !compressed_image(image); /* there is no row of texels in blocks */
    }
    bool uneven;
    m->type = (DkImageType)(t->target + 1);
    m->msMode = tex_ms_mode(t);
    m->mipLevels = at_least_one(t->levels);
    m->dimensions[1] = at_least_one(t->height);
    m->dimensions[2] = o2n_nvn_dk_depth(t->target, t->depth, &uneven);
    if (uneven) {
        ONCE("NVN: a cube map array of depth %d, not a multiple of the 6 faces of a cube: deko3d "
             "gets the %u whole cubes",
             t->depth, m->dimensions[2]);
    }
    if (lie == LIE_PITCH) {
        m->flags |= DkImageFlags_PitchLinear;
        m->pitchStride = t->stride;
        return t->stride != 0;
    }
    if (tex_tile(t, lie, &m->tileSize)) {
        m->flags |= DkImageFlags_CustomTileSize;
    }
    return true;
}

/* Turns the maker of a whole 2D chain into that of its levels from cut on.
   deko3d sizes each level from the level's own size and the chain's block
   height (dk_image.cpp calcLevelOffset), so a chain that starts at level cut
   with the block height that level has in the full chain lies exactly as those
   levels do there. tex_cut checks that the sizes add up. */
static void maker_cut(const NvnTex *t, uint32_t cut, DkImageLayoutMaker *m)
{
    m->mipLevels -= cut;
    m->dimensions[0] = at_least_one((int32_t)(m->dimensions[0] >> cut));
    m->dimensions[1] = at_least_one((int32_t)(m->dimensions[1] >> cut));
    /* An image's first level gets its block height as set, only later levels
       shrink it (deko3d adjustTileSize halves it while half of it still covers
       the level's rows). So shrink it here, as the full chain would have by
       this level. */
    const uint32_t rows = block_rows(t->format, m->dimensions[1]);
    while (m->tileSize && (4u << m->tileSize) >= rows) {
        m->tileSize = (DkTileSize)(m->tileSize - 1);
    }
}

/* MINIMAL_LAYOUT keeps the taller blocks of the layout *out only where they
   cost no memory over blocks of one GOB. */
static void layout_minimal(DkImageLayoutMaker *m, DkImageLayout *out)
{
    DkImageLayout low;
    m->tileSize = DkTileSize_OneGob;
    dkImageLayoutInitialize(&low, m);
    if (dkImageLayoutGetSize(&low) != dkImageLayoutGetSize(out)) {
        *out = low;
    }
}

/* The deko3d layout of t from level cut on; 0 is the whole chain. */
static bool layout_make(const NvnTex *t, uint32_t cut, DkImageLayout *out)
{
    const O2nNvnFormat *const known = o2n_nvn_format(t->format);
    const uint32_t image = known ? known->image : 0;
    const TexLie lie = tex_lie(t, image);
    DkImageLayoutMaker m;
    /* The maker reads the deko3d device. */
    if (lie == LIE_UNKNOWN || !__atomic_load_n(&g_nvn.device_up, __ATOMIC_ACQUIRE) ||
        !maker_fill(t, image, lie, &m)) {
        return false;
    }
    if (cut && lie != LIE_ROW) { /* a row has one level */
        if (t->target != NVN_TARGET_2D || lie != LIE_SLICES || cut >= m.mipLevels) {
            return false;
        }
        maker_cut(t, cut, &m);
    }
    dkImageLayoutInitialize(out, &m);
    if (!cut && lie == LIE_SLICES && (t->flags & NVN_TEX_MINIMAL_LAYOUT) && !t->has_layout &&
        m.tileSize != DkTileSize_OneGob) {
        layout_minimal(&m, out);
    }
    return true;
}

bool o2n_nvn_layout(
const NvnTex *t, DkImageLayout *out)
{
    return layout_make(t, 0, out);
}

bool o2n_nvn_layout_cut(const NvnTex *t, DkImageLayout *out)
{
    return layout_make(t, t->cut, out);
}

static void view_swizzle(DkImageView *out, const uint8_t *channel)
{
    for (uint32_t i = 0; i < 4; i++) {
        out->swizzle[i] = (DkImageSwizzle)channel[i];
    }
}

/* The levels a view sets.
 The image starts at the texture's level cut
   (texture_size): the range moves down by that, and at least one level of it
   stays. A count of 0 (all the rest) stays 0. */
static void view_levels(DkImageView *out, const NvnView *v, uint32_t cut)
{
    const uint32_t from = v->base_level, to = from + v->nlevels;
    const uint32_t first = from > cut ? from - cut : 0;
    const uint32_t left = to > cut + first ? to - cut - first : 1;
    out->mipLevelOffset = (uint8_t)first;
    out->mipLevelCount = v->nlevels ? (uint8_t)left : 0;
}

/* What the game's view v sets, over what the view *out of texture h has. */
static void view_over(const NvnTexHost *h, const NvnView *v, DkImageView *out)
{
    if (v->set & NVN_VIEW_DSMODE) {
        out->dsSource = v->dsmode ? DkDsSource_Stencil : DkDsSource_Depth;
    }
    if (v->set & NVN_VIEW_SWIZZLE) {
        view_swizzle(out, v->swizzle);
    }
    /* Texels in a row cannot be seen as a tiled image, nor the reverse. */
    if ((v->set & NVN_VIEW_TARGET) && !h->buffer && v->target < NVN_TARGET_BUFFER) {
        out->type = (DkImageType)(v->target + 1);
    }
    if (v->set & NVN_VIEW_LAYERS) {
        out->layerCount = v->nlayers;
        out->layerOffset = v->min_layer;
    }
    if (v->set & NVN_VIEW_LEVELS) {
        view_levels(out, v, h->cut);
    }
    const O2nNvnFormat *const seen_as =
        v->set & NVN_VIEW_FORMAT ? o2n_nvn_format(v->format) : NULL;
    if (seen_as && seen_as->image) { /* else the texture's own format stays */
        out->format = (DkImageFormat)seen_as->image;
    }
}

/* The deko3d view of texture slot tex: what the texture itself was made
   with, then what the game's view v (may be NULL) sets over it. */
bool o2n_nvn_view(uint32_t tex, const NvnView *v, DkImageView *out)
{
    const NvnTexHost *const h = nvn_tex_host(tex);
    if (!h || !h->ok) {
        return false;
    }
    dkImageViewDefaults(out, &h->img);
    if (h->has_swizzle) {
        view_swizzle(out, h->swizzle);
    }
    if (h->dsmode) {
        out->dsSource = DkDsSource_Stencil;
    }
    if (v) {
        view_over(h, v, out);
    }
    return true;
}

/* --- figures of the game's waits (NvnFeedStat, gpu_frame_ahead) --------------- */

NvnWaited g_nvn_waited;
NvnFeedStat g_nvn_feed;
/* What all threads waited for each sync, in ticks: the sum so far, and what it
   was at the last look (o2n_nvn_feed_pick, status thread). */
static struct {
    uint64_t ticks, looked;
} g_sync_waited[NVN_MAX_SYNCS];
/* The sync the figures follow (1-based), and when the last wait for it
   returned; 0 again once a fence on it was counted. */
static uint32_t g_feed_slot;
static uint64_t g_feed_ret;
/* The window texture thread's last window wait: when it ended (0 once the
   thread's next fence wait was counted) and how long it was. Pairs of it
   and that fence wait: the last 8, logged when the game changes its present
   interval (NvnFeedStat.pair_bins has them all). */
static uint32_t g_ctl_n;
static uint64_t g_ctl_w[8], g_ctl_t[8];
static uint64_t g_win_dur, g_win_ret;

/* `slot` was waited for longest at this look. gpu_frame_ahead takes it for
   the game's frame sync, for good, if the look before said the same and the
   thread that waits for it is the one that takes the window textures. */
static void frame_sync_seen(uint32_t slot)
{
    const uint64_t waiter = __atomic_load_n(&g_nvn_feed.wait.tls, __ATOMIC_RELAXED);
    if (__atomic_load_n(&g_nvn_fa.slot, __ATOMIC_RELAXED) ||
        __atomic_load_n(&g_feed_slot, __ATOMIC_RELAXED) != slot || !waiter ||
        __atomic_load_n(&g_nvn_feed.window.tls, __ATOMIC_RELAXED) != waiter) {
        return;
    }
    if (__atomic_load_n(&g_nvn.syncs[slot - 1].used, __ATOMIC_ACQUIRE)) {
        __atomic_store_n(&g_nvn_fa.slot, slot, __ATOMIC_RELAXED);
    }
}

/* The sync waited for longest since the last call (1-based, 0: none was),
   and how long. The figures follow it from here on. */
uint32_t o2n_nvn_feed_pick(uint64_t *ticks)
{
    uint32_t longest = 0;
    *ticks = 0;
    for (uint32_t slot = 1; slot <= NVN_MAX_SYNCS; slot++) {
        __auto_type sync = &g_sync_waited[slot - 1];
        const uint64_t before = sync->looked;
        sync->looked = __atomic_load_n(&sync->ticks, __ATOMIC_RELAXED);
        if (sync->looked - before > *ticks) {
            *ticks = sync->looked - before;
            longest = slot;
        }
    }
    if (longest) {
        frame_sync_seen(longest);
        __atomic_store_n(&g_feed_slot, longest, __ATOMIC_RELAXED);
    }
    return longest;
}

NvnTimestamps g_nvn_ts;
bool g_nvn_present_game;
/* gpu_present_wait = game: the TLS address of the thread that took the newest
   window texture, and the number of the present that frees that texture. What
   the thread queues before that present is held back in the replay
   (NvnPostEntry.need): some games never wait for the texture's sync, and
   would draw into a picture that is yet to be shown. */
static uint32_t g_acq_need;
static uint64_t g_acq_tls;

void o2n_nvn_set_present_wait(bool by_game)
{
    g_nvn_present_game = by_game;
}

/* --- calls to the service thread ---------------------------------------------- */

/* A game thread waited `ticks` for call op: for the GPU or the display, or
   else for the service itself. */
static void rpc_waited(uint32_t op, uint64_t ticks)
{
    uint32_t why;
    switch (op) {
    case NC_SYNC_POLL:
    case NC_QUEUE_FINISH:
    case NC_PRESENT:
        why = 0;
        break;
    default:
        why = 1;
        break;
    }
    __atomic_fetch_add(&g_nvn_waited.ticks[why], ticks, __ATOMIC_RELAXED);
    uint64_t longest = __atomic_load_n(&g_nvn_waited.longest, __ATOMIC_RELAXED);
    while (ticks > longest &&
           !__atomic_compare_exchange_n(&g_nvn_waited.longest, &longest, ticks, true,
                                        __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
        /* another thread changed it: longest is its value now */
    }
}

static void slow_call_log(uint32_t op, uint64_t ms)
{
    u64 self = 0;
    svcGetThreadId(&self, CUR_THREAD_HANDLE);
    O2N_INFO("NVN: about the slow service call above: thread %lu had asked for NC_* number %u "
             "(%lu ms)",
             (unsigned long)self, op, (unsigned long)ms);
}

/* Runs c on the service thread, after everything queued before it, and
   waits for the answer. */
static uint32_t rpc(NvnCall *c)
{
    enum { SLOW_MS = 100, SLOW_LINES = 32 };
    static uint32_t slow_lines;
    const uint32_t op = c->op; /* the caller's object, but the service thread writes to it */
    const uint64_t start = armGetSystemTick();
    const uint32_t untaken = o2n_gfx_run(o2n_nvn_service, c, NVN_RPC_MS);
    const uint64_t took = armGetSystemTick() - start;
    rpc_waited(op, took);
    if (untaken) {
        /* The service thread never answered, so this is the answer. */
        O2N_ERR("NVN: the service thread did not take call %u: 0x%x", c->op, untaken);
        c->result = untaken;
    }
    /* gfx has written its own line about a slow call by now; this one names
       the call. */
    const uint64_t ms = armTicksToNs(took) / 1000000ull;
    if (ms >= SLOW_MS && __atomic_fetch_add(&slow_lines, 1, __ATOMIC_RELAXED) < SLOW_LINES) {
        slow_call_log(op, ms);
    }
    return c->result;
}

/* --- calls that are queued instead (NvnPost) ----------------------------------- */

NvnPost g_nvn_post;

bool o2n_nvn_post_busy(void)
{
    const NvnPost *q = &g_nvn_post;
    uint32_t done = __atomic_load_n(&q->tail, __ATOMIC_ACQUIRE);
    return done != __atomic_load_n(&q->head, __ATOMIC_ACQUIRE);
}

/* A lock on the kernel's address arbiter: 0 free, 1 held, 2 held with
   threads that may be asleep on it. */
static void post_lock(uint32_t *l)
{
    uint32_t seen = 0;
    if (__atomic_compare_exchange_n(l, &seen, 1, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
        return;
    }
    while (__atomic_exchange_n(l, 2, __ATOMIC_ACQUIRE) != 0) {
        /* Sleeps only while the word is still 2. */
        svcWaitForAddress(l, ArbitrationType_WaitIfEqual, 2, -1);
    }
}

/* Frees l and wakes one of the threads that may sleep on it. */
static void post_unlock(uint32_t *l)
{
    uint32_t was = __atomic_exchange_n(l, 0, __ATOMIC_RELEASE);
    if (was == 2) {
        svcSignalToAddress(l, SignalType_Signal, 0, 1);
    }
}

/* Takes len entries of the copy ring NvnPost.ctl from position *pos on and
   returns where they start. They never wrap: the end of the ring is skipped
   if they do not fit there. Positions count on past the ring's size. */
static uint32_t ring_take(uint32_t *pos, uint32_t len)
{
    uint32_t left = NVN_POST_CTL - *pos % NVN_POST_CTL;
    uint32_t at = len > left ? *pos + left : *pos;
    *pos = at + len;
    return at;
}

/* Where the submit that is being queued goes in the ring: its list of handles
   (0), then its lists (from 1 on). The queue's lock guards it. Not on the
   stack, which is a thread's of the game. */
static uint32_t g_post_at[1 + NVN_POST_HANDLES];

/* Lays out a submit of n lists of len[] entries from ring position pos on, in
   g_post_at. Returns the ring's head after it. Lock held. */
static uint32_t ring_plan(uint32_t pos, const uint32_t *len, uint32_t n)
{
    uint32_t *at = g_post_at;
    if (n) {
        *at++ = ring_take(&pos, n);
    }
    while (n--) {
        *at++ = ring_take(&pos, *len++);
    }
    return pos;
}

/* The entries each list of a submit needs in the ring, its end entry
   included. 0 if all can be copied, else why not: the error of
   o2n_nvn_cmd_pieces, or 1 for too many handles. */
static int32_t post_measure(const uint64_t *h, uint32_t n, uint32_t *len)
{
    if (n > NVN_POST_HANDLES) {
        return 1;
    }
    for (uint32_t i = 0; i < n; i++) {
        int32_t pieces = o2n_nvn_cmd_pieces(h[i], NVN_POST_CTL / 2);
        if (pieces < 0) {
            return pieces;
        }
        len[i] = (uint32_t)pieces + 1;
        if ((uint32_t)pieces > __atomic_load_n(&g_nvn_post.stat.longest, __ATOMIC_RELAXED)) {
            __atomic_store_n(&g_nvn_post.stat.longest, (uint32_t)pieces, __ATOMIC_RELAXED);
        }
    }
    return 0;
}

/* The service thread has to take this submit from the game's own memory: for
   the counters and the log. why: what post_measure said. */
static void post_unfit(NvnPost *q, int32_t why, uint32_t n)
{
    const char *reason = "a list does not read as one";
    uint64_t *count = &q->stat.broken;
    if (why == -2) {
        reason = "a list is too long to copy";
        count = &q->stat.too_long;
    } else if (why == 1) {
        reason = "more than the queue holds";
    }
    __atomic_add_fetch(&q->stat.not_queued, 1, __ATOMIC_RELAXED);
    __atomic_add_fetch(count, 1, __ATOMIC_RELAXED);
    NOTE_ONCE("NVN: the game waits while a submit of %u command buffers is taken in: %s", n,
              reason);
}

/* Takes the queue's lock at a moment when an entry and the ring have room for
   n lists of len[] entries, and plans where those go (ring_plan). *end: the
   ring's head after them. False, without the lock: there will be no room. */
static bool post_enter(NvnPost *q, const uint32_t *len, uint32_t n, uint32_t *end)
{
    for (;;) {
        post_lock(&q->lock);
        *end = ring_plan(q->ctl_head, len, n);
        const uint32_t need = *end - q->ctl_head;
        const bool possible = need <= NVN_POST_CTL;
        if (possible &&
            q->head - __atomic_load_n(&q->tail, __ATOMIC_ACQUIRE) < NVN_POST_SLOTS &&
            *end - __atomic_load_n(&q->ctl_tail, __ATOMIC_ACQUIRE) <= NVN_POST_CTL) {
            return true;
        }
        post_unlock(&q->lock);
        if (!possible) {
            __atomic_add_fetch(&q->stat.not_queued, 1, __ATOMIC_RELAXED);
            __atomic_add_fetch(&q->stat.no_room, 1, __ATOMIC_RELAXED);
            NOTE_ONCE("NVN: the game waits for a submit of %u command buffers: %u control entries "
                      "are more than the copy ring has room for (%u)",
                      n, need, NVN_POST_CTL);
            return false;
        }
        /* The service thread is a whole queue behind. It gets time to catch
           up, unless it is stuck and never will. */
        if (o2n_gfx_stuck()) {
            return false;
        }
        __atomic_add_fetch(&q->stat.full_waits, 1, __ATOMIC_RELAXED);
        o2n_gfx_kick();
        svcSleepThread(200000);
    }
}

/* Copies the n lists of a submit to their places in the ring; the copied list
   of handles, which name the copies. Lock held. */
static const uint64_t *post_copy(NvnPost *q, const uint64_t *h, uint32_t n, const uint32_t *len)
{
    uint64_t *handles = &q->ctl[g_post_at[0] % NVN_POST_CTL];
    for (uint32_t i = 0; i < n; i++) {
        uint64_t *list = &q->ctl[g_post_at[i + 1] % NVN_POST_CTL];
        o2n_nvn_cmd_flatten(h[i], list, (int32_t)len[i] - 1);
        handles[i] = (uint64_t)(uintptr_t)list;
    }
    return handles;
}

/* The present that has to run before what this thread queues now, 0: none.
   Only for the thread that took the newest window texture, and until the
   present that frees that texture has run (gpu_present_wait). */
static uint32_t post_need(const NvnPost *q)
{
    if (!g_nvn_present_game || tls_self() != __atomic_load_n(&g_acq_tls, __ATOMIC_ACQUIRE)) {
        return 0;
    }
    const uint32_t need = __atomic_load_n(&g_acq_need, __ATOMIC_ACQUIRE);
    const uint32_t run = __atomic_load_n(&q->presents_run, __ATOMIC_ACQUIRE);
    return (int32_t)(run - need) < 0 ? need : 0;
}

/* A present of texture tex of window win (1-based) is about to be queued:
   gives it its number, which is also that of the texture's last present. */
static void post_present(NvnPost *q, uint64_t win, uint32_t tex)
{
    const uint32_t number = __atomic_add_fetch(&q->presents_posted, 1, __ATOMIC_RELEASE);
    const uint32_t waiting = number - __atomic_load_n(&q->presents_run, __ATOMIC_ACQUIRE);
    if (__atomic_load_n(&q->stat.presents_most, __ATOMIC_RELAXED) < waiting) {
        __atomic_store_n(&q->stat.presents_most, waiting, __ATOMIC_RELAXED);
    }
    if (win - 1 < NVN_MAX_WINDOWS && tex < NVN_WINDOW_TEXTURES) {
        __atomic_store_n(&g_nvn.wins[win - 1].present_seq[tex], number, __ATOMIC_RELEASE);
    }
}

/* Queues c for the service thread, which it wakes, without waiting for it.
   False if queueing is off or c cannot be queued: the caller then uses rpc,
   which keeps the order, as it runs all that is queued first.
   A submit brings n handles. The game may use its control memory again at
   once, so the handles and the lists they name are copied into the ring; a
   submit with a list that does not read, or that is too large to copy, is
   not queued, and the game's memory holds while rpc waits.
   kind: 0 submit, 1 fence, 2 queue wait, 3 present, 4 texture or sync
   finalize. */
static bool post(const NvnCall *c, const uint64_t *h, uint32_t n, uint32_t kind)
{
    NvnPost *q = &g_nvn_post;
    uint32_t len[NVN_POST_HANDLES], end;
    const int32_t unfit = post_measure(h, n, len);
    if (!__atomic_load_n(&q->on, __ATOMIC_ACQUIRE)) {
        return false;
    }
    if (unfit) {
        post_unfit(q, unfit, n);
        return false;
    }
    if (o2n_gfx_stuck()) {
        __atomic_add_fetch(&q->stat.not_queued, 1, __ATOMIC_RELAXED);
        return false;
    }
    if (!post_enter(q, len, n, &end)) {
        return false;
    }

    /* Under the lock: the entry, then the counts others wait on, and last the
       head, with which the service thread may take the entry. */
    NvnPostEntry *entry = &q->e[q->head % NVN_POST_SLOTS];
    entry->c = *c;
    entry->handles = n ? post_copy(q, h, n, len) : NULL;
    entry->ctl_end = q->ctl_head = end;
    entry->need = post_need(q);
    switch (c->op) {
    case NC_QUEUE_FENCE:
        __atomic_add_fetch(&g_nvn.syncs[(uint32_t)c->a[1] - 1].posted, 1, __ATOMIC_RELEASE);
        break;
    case NC_PRESENT:
        post_present(q, c->a[1], (uint32_t)c->a[2]);
        break;
    default:
        break;
    }
    __atomic_store_n(&q->head, q->head + 1, __ATOMIC_RELEASE);
    q->stat.queued[kind]++;
    post_unlock(&q->lock);
    o2n_gfx_kick();
    return true;
}

/* Whether as many presents are queued and not run as may be. *run: how many
   have run. No if the service thread is stuck: waiting would not help. */
static bool presents_full(const NvnPost *q, uint32_t *run)
{
    *run = __atomic_load_n(&q->presents_run, __ATOMIC_ACQUIRE);
    const uint32_t ahead = __atomic_load_n(&q->presents_posted, __ATOMIC_ACQUIRE) - *run;
    return ahead >= NVN_POST_PRESENTS_AHEAD && !o2n_gfx_stuck();
}

/* Before a present is queued: waits until fewer than NVN_POST_PRESENTS_AHEAD
   presents are queued and not run. Counts as waiting for the display. */
static void present_room(void)
{
    NvnPost *q = &g_nvn_post;
    uint32_t run;
    if (!__atomic_load_n(&q->on, __ATOMIC_ACQUIRE) || !presents_full(q, &run)) {
        return;
    }
    const uint64_t start = armGetSystemTick();
    __atomic_add_fetch(&q->stat.present_waits, 1, __ATOMIC_RELAXED);
    do {
        o2n_gfx_kick();
        svcWaitForAddress(&q->presents_run, ArbitrationType_WaitIfEqual, (s32)run, 100000000ll);
    } while (presents_full(q, &run));
    __atomic_fetch_add(&g_nvn_waited.ticks[0], armGetSystemTick() - start, __ATOMIC_RELAXED);
}

static void ensure_device(void)
{
    if (!__atomic_load_n(&g_nvn.device_up, __ATOMIC_ACQUIRE)) {
        NvnCall c = {.op = NC_DEVICE, .a = {g_nvn.origin, g_nvn.depth}};
        rpc(&c);
    }
}

/* Claims a free record of a host table: n records, stride bytes apart, whose
   uint32_t `used` is at *used in the first. Its 1-based slot, 0: all taken. */
static uint32_t take_slot(uint32_t *used, size_t stride, uint32_t n)
{
    uint8_t *at = (uint8_t *)used;
    uint32_t slot = 0;
    o2n_spin_lock(&g_nvn.lock);
    for (uint32_t i = 1; i <= n && !slot; i++, at += stride) {
        if (!*(uint32_t *)at) {
            *(uint32_t *)at = 1;
            slot = i;
        }
    }
    o2n_spin_unlock(&g_nvn.lock);
    return slot;
}

/* --- pools and their GPU addresses --------------------------------------------- */

static NvnPoolHost *pool_at(uint32_t slot)
{
    return slot - 1u < NVN_MAX_POOLS ? &g_nvn.pools[slot - 1u] : NULL;
}

/* The runtime's record of the game's pool object, NULL if it is not one. */
static NvnPoolHost *pool_host(const NvnPool *p)
{
    return p && p->magic == NVN_POOL_MAGIC ? pool_at(p->slot) : NULL;
}

/* Whether the pool has one GPU address for all of it: its own memory block,
   a virtual pool's range or a shader code pool's made-up address. */
static bool pool_whole(const NvnPoolHost *h)
{
    return __atomic_load_n(&h->state, __ATOMIC_ACQUIRE) == 1;
}

/* The pool's GPU address, 0 if it cannot have one. The first use makes it. */
static uint64_t pool_gpu(const NvnPool *p)
{
    const NvnPoolHost *h = pool_host(p);
    if (!h) {
        return 0;
    }
    if (__atomic_load_n(&h->state, __ATOMIC_ACQUIRE) == 0) {
        rpc(&(NvnCall){.op = NC_POOL_BLOCK, .a = {p->slot}});
    }
    return pool_whole(h) ? h->gpu : 0;
}

/* The GPU address of [off, off + size) if one partial block of the pool
   covers it, else 0. The window index gives it without a service call. */
static uint64_t partial_addr(const NvnPoolHost *h, uint64_t off, uint64_t size)
{
    NvnRange **win = __atomic_load_n(&h->part.win, __ATOMIC_ACQUIRE);
    uint64_t w = off >> NVN_RANGE_SHIFT;
    if (!win || w >= h->part.nwin) {
        return 0;
    }
    const NvnRange *r = __atomic_load_n(&win[w], __ATOMIC_ACQUIRE);
    return r && off >= r->lo && off + size <= r->hi ? r->gpu + (off - r->lo) : 0;
}

/* Asks the service thread for the address, and memory where there is none. */
static uint64_t range_call(uint32_t slot, uint64_t off, uint64_t size, uint32_t how)
{
    NvnCall c = {.op = NC_RANGE, .a = {slot, off, size, 0, how}};
    rpc(&c);
    return c.a[3];
}

/* The GPU address of [off, off + size) in the pool of a slot; 0 if there is
   none. For whom, in the bits of NC_RANGE:
     0                  the game is told it
     NVN_RANGE_DATA     the GPU itself reads or writes there
     NVN_RANGE_STANDIN  (buffers) if the range cannot get memory, the address of
                        the service's stand-in block, so that the GPU never reads
                        at 0
   The first two differ in a shader code pool only. It can have partial blocks,
   made for textures in it before it had an address of its own, and those are
   for the GPU: the game names its shaders by the addresses it is told, and a
   real one could not be traced back to the shader's code
   (NVN_SHADER_POOL_GPU). It gets the made-up address, from the service
   thread. */
static uint64_t slot_addr(uint32_t slot, int64_t off, uint64_t size, uint32_t who)
{
    NvnPoolHost *const h = pool_at(slot);
    if (!h || off < 0) {
        return 0;
    }
    const uint64_t at = (uint64_t)off, bytes = size ? size : 1;
    const bool code = h->flags & NVN_POOL_SHADER_CODE;
    if (!code) {
        who &= ~NVN_RANGE_DATA;
    }
    if (!(who & NVN_RANGE_DATA)) {
        /* The game now knows an address in this virtual pool, so from here on
           MapVirtual has to map each run at once (nvn_vpool.c). */
        if ((h->flags & NVN_POOL_VIRTUAL) && !__atomic_load_n(&h->virt.told, __ATOMIC_ACQUIRE)) {
            __atomic_store_n(&h->virt.told, 1, __ATOMIC_RELEASE);
        }
        /* Runs still to be mapped (virt.pending): the service thread has to map those
           under the range before the address is used. */
        if (pool_whole(h) && !__atomic_load_n(&h->virt.pending, __ATOMIC_ACQUIRE)) {
            return h->gpu + at;
        }
    }
    const bool blocks = !code || (who & NVN_RANGE_DATA);
    const uint64_t gpu = blocks ? partial_addr(h, at, bytes) : 0;
    return gpu ? gpu : range_call(slot, at, bytes, who);
}

static uint64_t pool_addr(const NvnPool *p, int64_t off, uint64_t size, uint32_t who)
{
    return pool_host(p) ? slot_addr(p->slot, off, size, who) : 0;
}

/* The shader code pool (its slot) whose made-up addresses have [a, a + n),
   with the offset in it in *off; 0 if none. a is one of NVN_SHADER_POOL_LO
   to HI. */
static uint32_t shader_pool_at(uint64_t a, uint64_t n, uint64_t *off)
{
    const uint32_t slot = (uint32_t)((a - NVN_SHADER_POOL_GPU(0)) >> 32);
    const uint64_t base = NVN_SHADER_POOL_GPU(slot);
    const NvnPoolHost *h = pool_at(slot);
    *off = a - base;
    if (!h || !__atomic_load_n(&h->used, __ATOMIC_ACQUIRE) || !(h->flags & NVN_POOL_SHADER_CODE) ||
        !pool_whole(h) || h->gpu != base) {
        return 0;
    }
    return *off + (n ? n : 1) <= h->size ? slot : 0;
}

/* The game gave a command a buffer address in the space where shader code
   pools have their made-up addresses (nvnBufferGetAddress of a buffer in
   one): the real address of those n bytes, or a itself if no such pool holds
   them. */
static uint64_t shader_pool_data(uint64_t a, uint64_t n, const char *what)
{
    uint64_t off, gpu = 0;
    const uint32_t slot = shader_pool_at(a, n, &off);
    if (slot) {
        gpu = slot_addr(slot, (int64_t)off, n, NVN_RANGE_DATA | NVN_RANGE_STANDIN);
        NOTE_ONCE(
"NVN: %s: 0x%lx is not a GPU address but the data of shader code pool %u, at + "
                  "0x%lx; 0x%lx is taken for it (0x%lx bytes)",
                  what, (unsigned long)a, slot, (unsigned long)off, (unsigned long)gpu,
                  (unsigned long)n);
    } else {
        ONCE("NVN: %s: address 0x%lx is among those the runtime gives shader code pools, but "
             "no pool has it; used as it is",
             what, (unsigned long)a);
    }
    return gpu ? gpu : a;
}

/* --- buffer addresses that are CPU pointers -------------------------------------
 *
 * On a Switch 2 a pool made over the game's own memory has the same address
 * on the GPU as on the CPU (o2n/nvn_vmap.h), so a game may hand a command the
 * pointer it writes through. Here a pool's GPU address is another one. Every
 * buffer address in a command (copies, ClearBuffer, uniform, storage, vertex
 * and index buffers, indirect and multi-draw arguments, indirect dispatch,
 * counter and value reports, UpdateUniformBuffer) is therefore checked, and
 * a pointer into a pool's memory is turned into the GPU address of its bytes.
 *
 * This runs tens of thousands of times a frame, so it goes in steps. First a
 * bitmap with one bit per 2 MiB of the 39-bit address space, set where any
 * pool ever had memory: a clear bit means a GPU address, and most calls end
 * there. A plain bound on the numbers would not do, as the heap lands
 * somewhere else on every boot and can overlap deko3d's GPU range; when it
 * does, most GPU addresses pass the bitmap. Then the index of all GPU blocks
 * the runtime handed out (g_nvn_gpu_spans, a binary search) says whether it
 * is one of those. Only what is left is looked up in the pools' memory. */
#define CPU_GRAIN_SHIFT 21
#define CPU_GRAINS (1ull << (39 - CPU_GRAIN_SHIFT))
static uint64_t g_cpu_map[CPU_GRAINS / 64]; /* bits are set, never cleared */
static bool g_cpu_far;                      /* some pool's memory lies above the map */
static uint32_t g_pool_top;                 /* highest pool slot used so far */

O2nSpanSet g_nvn_gpu_spans;
NvnAddrStat g_nvn_addr;

/* Raises *high to v, if it is lower. */
static void raise_to(uint32_t *high, uint32_t v)
{
    uint32_t was = __atomic_load_n(high, __ATOMIC_RELAXED);
    while (was < v) {
        if (__atomic_compare_exchange_n(high, &was, v, true, __ATOMIC_RELEASE, __ATOMIC_RELAXED)) {
            return;
        }
    }
}

/* A pool was made in slot, over [mem, mem + size). */
static void cpu_span_note(uint32_t slot, const void *mem, uint64_t size)
{
    if (mem && size) {
        uint64_t lo = (uint64_t)(uintptr_t)mem, last = (lo + size - 1) >> CPU_GRAIN_SHIFT;
        uint64_t grain = lo >> CPU_GRAIN_SHIFT;
        for (; grain <= last && grain < CPU_GRAINS; grain++) {
            __atomic_fetch_or(&g_cpu_map[grain / 64], 1ull << (grain % 64), __ATOMIC_RELEASE);
        }
        if (grain <= last) {
            __atomic_store_n(&g_cpu_far, true, __ATOMIC_RELEASE);
        }
    }
    raise_to(&g_pool_top, slot);
}

/* The first step: may a be a pointer into a pool's memory at all? */
static bool cpu_grain_hit(uint64_t a)
{
    uint64_t grain = a >> CPU_GRAIN_SHIFT;
    if (grain >= CPU_GRAINS) {
        return __atomic_load_n(&g_cpu_far, __ATOMIC_ACQUIRE);
    }
    return (__atomic_load_n(&g_cpu_map[grain / 64], __ATOMIC_ACQUIRE) >> (grain % 64)) & 1;
}

/* Whether a lies in the pool's whole GPU block or in one of its partial
   blocks: a walk over all its windows, thousands for a large pool. A block
   covers many windows in a row, and is looked at once for them. */
static bool pool_gpu_holds(const NvnPoolHost *h, uint64_t a)
{
    if (pool_whole(h) && h->gpu && a - h->gpu < h->size) {
        return true;
    }
    NvnRange **at = __atomic_load_n(&h->part.win, __ATOMIC_ACQUIRE);
    const NvnRange *last = NULL;
    for (uint32_t left = at ? h->part.nwin : 0; left; left--) {
        const NvnRange *r = __atomic_load_n(at++, __ATOMIC_ACQUIRE);
        if (r == last) {
            continue;
        }
        last = r;
        if (r && a - r->gpu < r->hi - r->lo) {
            return true;
        }
    }
    return false;
}

/* The second step: is a in a GPU block the runtime gave out? The index also
   has partial blocks that a larger one has replaced in the windows. They
   stay mapped as long as the pool lives, so their addresses still count. */
static bool gpu_given(uint64_t a)
{
    uint32_t slot = 0;
    int found = o2n_spanset_find(&g_nvn_gpu_spans, a, &slot);
    if (found >= 0) {
        const NvnPoolHost *h = found == 1 ? pool_at(slot) : NULL;
        return h && __atomic_load_n(&h->used, __ATOMIC_ACQUIRE);
    }
    /* The index cannot say (it was full): look at every pool. */
    __atomic_add_fetch(&g_nvn_addr.walks, 1, __ATOMIC_RELAXED);
    const NvnPoolHost *h = g_nvn.pools;
    const NvnPoolHost *const end = h + __atomic_load_n(&g_pool_top, __ATOMIC_ACQUIRE);
    while (h < end && !(__atomic_load_n(&h->used, __ATOMIC_ACQUIRE) && pool_gpu_holds(h, a))) {
        h++;
    }
    return h < end;
}

/* Where in the memory of the pools a range of CPU addresses is. */
typedef struct {
    uint32_t slot; /* of the pool that holds all of it, 0: none does */
    bool cross;    /* then: some pool holds its first byte, but not its last */
    uint64_t off;  /* in the pool */
} CpuPlace;

/* The third step: where [a, a + n) is. */
static CpuPlace cpu_place(uint64_t a, uint64_t n)
{
    CpuPlace found = {0};
    const uint32_t pools = cpu_grain_hit(a) ? __atomic_load_n(&g_pool_top, __ATOMIC_ACQUIRE) : 0;
    for (uint32_t i = 0; i < pools && !found.slot; i++) {
        const NvnPoolHost *const h = &g_nvn.pools[i];
        if (!__atomic_load_n(&h->used, __ATOMIC_ACQUIRE) || (h->flags & NVN_POOL_VIRTUAL)) {
            continue; /* a virtual pool has no memory of its own */
        }
        const int in =
            o2n_cpuaddr_in_pool(a, n, (uint64_t)(uintptr_t)h->cpu, h->size, &found.off);
        found.slot = in == O2N_CPUADDR_IN ? i + 1 : 0;
        found.cross |= in == O2N_CPUADDR_CROSS;
    }
    return found;
}

/* The info line about n bytes at a, a pointer into the memory of a pool that
   a command was given and that was turned into gpu. With what the CPU reads
   halfway in: a movie player fills its source just before the copy, so a GPU
   result that does not match this word means the GPU read other memory. */
static void cpu_pointer_log(const char *what, uint64_t a, uint64_t n, const CpuPlace *at,
                            uint64_t gpu)
{
#define CPU_POINTER_LOG(more, ...)                                                                 \
    O2N_INFO("NVN: %s: 0x%lx is not a GPU address here but where the CPU sees pool %u, at + "      \
             "0x%lx (on a Switch 2 both are the same); 0x%lx is taken for it (0x%lx bytes" more,   \
             what, (unsigned long)a, at->slot, (unsigned long)at->off, (unsigned long)gpu,         \
             (unsigned long)n, ##__VA_ARGS__)
    if (g_nvn.pools[at->slot - 1].flags & NVN_POOL_CPU_NO_ACCESS) {
        CPU_POINTER_LOG(")"); /* its pages may have been given back: not read */
    } else {
        const uint64_t mid = (a + n / 2) & ~3ull;
        CPU_POINTER_LOG("; at +0x%lx the CPU now reads %08x)", (unsigned long)(mid - a),
                        *(const volatile uint32_t *)(uintptr_t)mid);
    }
#undef CPU_POINTER_LOG
}

/* Steps two and three. *noted: this command's one info line was written. */
static uint64_t buf_addr_lookup(uint64_t a, uint64_t n, const char *what, bool *noted,
                                bool shrink)
{
    enum { LOOKS = 16 };
    static uint32_t looks;
    if (gpu_given(a)) {
        /* A number that is a pointer as well counts as the GPU address. The
           first few are looked up all the same, to have it logged. */
        if (__atomic_add_fetch(&looks, 1, __ATOMIC_RELAXED) <= LOOKS && cpu_place(a, n).slot) {
            NOTE_ONCE("NVN: %s: address 0x%lx fits both a GPU address the game got from the "
                      "runtime and the memory of a pool; taken as the GPU address",
                      what, (unsigned long)a);
        }
        return a;
    }

    CpuPlace at = cpu_place(a, n);
    if (!at.slot && at.cross && shrink) {
        ONCE("NVN: %s: the 0x%lx bytes at 0x%lx start inside a pool's memory and run out of it; "
             "their address is translated by the first byte",
             what, (unsigned long)n, (unsigned long)a);
        n = 1;
        at = cpu_place(a, n);
    }
    if (at.slot) {
        const uint64_t gpu =
            slot_addr(at.slot, (int64_t)at.off, n, NVN_RANGE_DATA | NVN_RANGE_STANDIN);
        if (!__atomic_exchange_n(noted, true, __ATOMIC_RELAXED)) {
            cpu_pointer_log(what, a, n, &at, gpu);
        }
        return gpu ? gpu : a;
    }
    if (at.cross) {
        ONCE("NVN: %s: the 0x%lx bytes at 0x%lx start inside a pool's memory and run out of it; "
             "their address is not translated",
             what, (unsigned long)n, (unsigned long)a);
    }
    return a; /* no pool's: the game's own business */
}

/* The GPU address for the n bytes at a, an address the game gave the command
   what. shrink: bytes that run past the end of the pool they begin in are
   still moved, by their first byte, instead of left alone. */
static uint64_t buf_addr(uint64_t a, uint64_t n, const char *what, bool *noted, bool shrink)
{
    if (a - NVN_SHADER_POOL_LO < NVN_SHADER_POOL_HI - NVN_SHADER_POOL_LO) {
        return shader_pool_data(a, n, what); /* past the GPU's 40 bits: a made-up address */
    }
    if (cpu_grain_hit(a)) {
        const uint64_t start = armGetSystemTick();
        a = buf_addr_lookup(a, n, what, noted, shrink);
        __atomic_add_fetch(&g_nvn_addr.slow, 1, __ATOMIC_RELAXED);
        __atomic_add_fetch(&g_nvn_addr.ticks, armGetSystemTick() - start, __ATOMIC_RELAXED);
    }
    return a;
}

static uint64_t game_buf_addr(uint64_t a, uint64_t n, const char *what, bool *noted)
{
    return buf_addr(a, n, what, noted, false);
}

/* Index buffers: indices past the pool's end are wrong whatever is done, but
   the ones before it can still be right. */
static uint64_t game_idx_addr(uint64_t a, uint64_t n, const char *what, bool *noted)
{
    return buf_addr(a, n, what, noted, true);
}

/* The pool (1-based slot) with a GPU block around gpu, from the index alone:
   0 none, -1 the index cannot say. Diagnostics read a descriptor per draw,
   and walking thousands of pools for each would eat the service thread. */
int o2n_nvn_gpu_pool(uint64_t gpu)
{
    uint32_t slot = 0;
    int found = o2n_spanset_find(&g_nvn_gpu_spans, gpu, &slot);
    if (found < 0) {
        return -1;
    }
    return found == 1 && slot <= nvn_pools_top() ? (int)slot : 0;
}

/* Where the CPU sees [gpu, gpu + size) if h has all of it, with one GPU block
   and CPU memory; else NULL. */
static const uint8_t *pool_cpu_at(const NvnPoolHost *h, uint64_t gpu, uint64_t size)
{
    if (!h->used || !h->cpu || !pool_whole(h) || gpu < h->gpu) {
        return NULL;
    }
    const uint64_t off = gpu - h->gpu;
    return off + size <= h->size ? h->cpu + off : NULL;
}

/* The CPU's pointer to [gpu, gpu + size), if one pool with a whole GPU block
   and CPU memory holds it all; else NULL. */
const uint8_t *o2n_nvn_gpu_to_cpu(uint64_t gpu, uint64_t size)
{
    const int in = o2n_nvn_gpu_pool(gpu);
    if (in > 0) {
        return pool_cpu_at(&g_nvn.pools[in - 1], gpu, size);
    }
    const uint8_t *found = NULL;
    if (in < 0) { /* the index cannot say */
        const NvnPoolHost *h = g_nvn.pools;
        for (uint32_t left = nvn_pools_top(); left && !found; left--) {
            found = pool_cpu_at(h++, gpu, size);
        }
    }
    return found;
}

/* --- CPU caches (gpu_cached_pools) -----------------------------------------------
 *
 * In the Switch 2's NVN driver nvnMemoryPoolFlushMappedRange and
 * InvalidateMappedRange are a bare ret: its GPU sees the CPU's caches. So its
 * games write CPU-cached pools and never flush what matters, and may have no
 * uncached pool at all. The Switch 1's GPU does not see the caches, and a
 * write that stays in a line is lost to it. By default (uncached) the memory
 * blocks of such pools are therefore mapped uncached for the CPU, as a
 * Switch 1 maps CPU-uncached pools: writes land in memory, reads are slow.
 * Pools the GPU never uses (shader code, command memory, which holds the
 * runtime's own records) get no block and stay cached. */
static uint32_t g_cached_pools;
/* The kernel left some GPU block over a cached pool cached for the CPU, as it
   does when a page is in an IPC call (libnx ignores that refusal; nvn_dk.c
   pool_attr_check finds it). From then on the game's flushes are done. */
static bool g_cached_left;

/* True for a pool that is cached for the CPU on the Switch 1 too. */
bool o2n_nvn_pool_cpu_cached(uint32_t flags)
{
    return g_cached_pools == O2N_CACHED_POOLS_CACHED && (flags & NVN_POOL_CPU_CACHED);
}

void o2n_nvn_set_cached_pools(uint32_t setting)
{
    g_cached_pools = setting;
}

void o2n_nvn_cached_pool_left(void)
{
    __atomic_store_n(&g_cached_left, true, __ATOMIC_RELAXED);
}

/* dcache_flush, but not of lazy memory that is not mapped yet: there is
   nothing in the caches for it, and dc civac there faults and maps it, so
   flushing a large new pool could use up all memory. */
static void dcache_flush_lazy(uint8_t *p, uint64_t n)
{
    const O2nCommit *c = &g_o2n_commit;
    uint64_t a = (uint64_t)(uintptr_t)p, end = a + n;
    if (!o2n_commit_inside(c, a)) {
        dcache_flush(p, n);
        return;
    }
    uint64_t chunk = 1ull << c->shift;
    while (a < end) {
        uint64_t start = a;
        while (a < end && o2n_commit_mapped(c, a)) {
            a = (a & ~(chunk - 1)) + chunk;
        }
        if (a != start) { /* a run of mapped chunks */
            dcache_flush((void *)(uintptr_t)start, (a < end ? a : end) - start);
        }
        a = (a & ~(chunk - 1)) + chunk; /* over the one that is not */
    }
}

/* The game's flush or invalidate of a pool range. With gpu_cached_pools =
   uncached there is nothing to do: what a GPU block covers is uncached, and
   the rest is cleaned when a block is made over it (libnx nvMapCreate, and
   the kernel as it changes the attribute). */
static void cache_flush(const NvnPool *p, int64_t off, size_t n)
{
    const NvnPoolHost *h = pool_host(p);
    if (!h || !h->cpu || !(h->flags & NVN_POOL_CPU_CACHED) || off < 0 ||
        (uint64_t)off >= h->size || !n) {
        return;
    }
    if (g_cached_pools != O2N_CACHED_POOLS_CACHED &&
        !__atomic_load_n(&g_cached_left, __ATOMIC_RELAXED)) {
        return;
    }
    uint64_t room = h->size - (uint64_t)off;
    dcache_flush_lazy(h->cpu + off, n < room ? n : room);
}

/* --- watched textures: how asset data arrives (diagnostic) -----------------------
 *
 * Asset textures (packaged or block-compressed) come tiled for the Switch 2
 * and have to be converted (see the next section), which needs the moment
 * their data is in the storage. That may be before nvnTextureInitialize or
 * after it, by a CPU write or a raw buffer copy; only copies into the texture
 * and WriteTexels are tiled by the GPU or the runtime. This section finds
 * out which it was for the first WATCH_MAX asset textures, and changes
 * nothing: it keeps a signature of the first 4 KiB of the storage from init
 * and compares it at the texture's first registration, at each status check
 * and at the stop, and it notes flushes and GPU writes over the storage. */

#define WATCH_MAX 256u
#define WATCH_LINES 8u    /* textures with log lines of their own */
#define SIG_BYTES 4096u   /* what a head signature reads at most */
#define WATCH_READ_MIN 72 /* what the line of a changed texture reads */

enum {
    WATCH_EMPTY = 1u << 0,      /* all zero at init */
    WATCH_REGISTERED = 1u << 1, /* in a texture pool */
    WATCH_REG_FILLED = 1u << 2, /* changed between init and that */
    WATCH_CHANGED = 1u << 3,    /* some check found it changed since init */
    WATCH_FLUSHED = 1u << 4,    /* the game flushed some of it */
    WATCH_COPIED = 1u << 5,     /* CopyBufferToBuffer wrote some of it */
    WATCH_TEX_WRITE = 1u << 6,  /* written as a texture */
    WATCH_BITS = 7
};

typedef struct {
    uint32_t ready; /* set last, with release: the rest can be read */
    uint32_t state;
    uint32_t tex, pool;
    uint32_t serial;    /* of the pool's host record, to know it is still that pool */
    const uint8_t *cpu; /* the storage; NULL: the CPU may not read it */
    uint64_t off, size, gpu;
    uint64_t sig; /* at init */
} WatchTex;

static WatchTex g_watch[WATCH_MAX];
static uint32_t g_watch_n;      /* entries taken (counts on when full) */
static uint32_t g_watch_total;  /* asset textures made */
static uint32_t g_watch_events; /* state bits that came up: is there news to log? */
static uint32_t g_watch_ticks;  /* status checks so far */
/* Pools (by pool_ix) that ever had an entry, so that flushes of all others
   cost one load. */
static uint8_t g_watch_in_pool[NVN_MAX_POOLS + 1];

/* A pool slot as an index into a per-pool table; 0 stands for a bad slot. */
static uint32_t pool_ix(uint32_t slot)
{
    return slot <= NVN_MAX_POOLS ? slot : 0;
}

static bool asset_tex(const NvnTex *t)
{
    return t->has_layout || format_block(t->format) != 0x11;
}

static uint32_t watch_count(void)
{
    uint32_t n = __atomic_load_n(&g_watch_n, __ATOMIC_RELAXED);
    return n < WATCH_MAX ? n : WATCH_MAX;
}

/* Entry i, NULL while its maker still fills it. */
static WatchTex *watch_at(uint32_t i)
{
    return __atomic_load_n(&g_watch[i].ready, __ATOMIC_ACQUIRE) ? &g_watch[i] : NULL;
}

static uint32_t watch_state(const WatchTex *w)
{
    return __atomic_load_n(&w->state, __ATOMIC_RELAXED);
}

/* Sets a state bit; true if it was not set before. */
static bool watch_set(WatchTex *w, uint32_t bit)
{
    if (__atomic_fetch_or(&w->state, bit, __ATOMIC_RELAXED) & bit) {
        return false;
    }
    __atomic_add_fetch(&g_watch_events, 1, __ATOMIC_RELAXED);
    return true;
}

/* A signature of the first SIG_BYTES of n bytes; 0 means they are all zero. */
static uint64_t head_sig(const uint8_t *p, uint64_t n)
{
    if (!p) {
        return 0;
    }
    const volatile uint64_t *w = (const volatile uint64_t *)p;
    uint64_t words = (n < SIG_BYTES ? n : SIG_BYTES) / 8, sig = 0, seen = 0;
    for (uint64_t i = 0; i < words; i++) {
        uint64_t v = w[i];
        seen |= v;
        sig = (sig ^ v) * 0x9E3779B97F4A7C15ull;
        sig ^= sig >> 32;
    }
    return !seen ? 0 : sig ? sig : 1;
}

/* What a status check reads of an entry, in the 16-byte steps of the safe
   copy: enough for the signature and for the log line. */
static uint64_t watch_read_size(const WatchTex *w)
{
    uint64_t n = w->size < SIG_BYTES ? w->size : SIG_BYTES;
    return ((n < WATCH_READ_MIN ? WATCH_READ_MIN : n) + 15) & ~15ull;
}

/* Whether the entry's pool still exists. Asked of the host record: the game
   may have freed its NvnPool object, and the status thread cannot take a
   fault. */
static bool watch_pool_alive(const WatchTex *w)
{
    const NvnPoolHost *h = pool_at(w->pool);
    return h && __atomic_load_n(&h->used, __ATOMIC_ACQUIRE) &&
           __atomic_load_n(&h->serial, __ATOMIC_RELAXED) == w->serial;
}

/* Whether what a status check reads is mapped and readable right now: a live
   pool can have lazy memory, or memory given back, which the status thread
   has no fault handler for. Memory the GPU has mapped or that is uncached
   for the CPU reads like any other; anything in an IPC call is left alone. */
static bool watch_readable(const WatchTex *w)
{
    uint64_t at = (uint64_t)(uintptr_t)w->cpu, end = at + watch_read_size(w);
    while (at < end) {
        const u32 harmless = MemAttr_IsDeviceMapped | MemAttr_IsUncached;
        MemoryInfo mi;
        u32 page;
        if (R_FAILED(svcQueryMemory(&mi, &page, at)) || mi.type == 0 || !(mi.perm & Perm_R) ||
            (mi.attr & ~harmless) || mi.addr + mi.size <= at) {
            return false;
        }
        at = mi.addr + mi.size;
    }
    return true;
}

static void watch_summary(const char *why)
{
    uint32_t tracked = watch_count(), have[WATCH_BITS] = {0}, missed = 0;
    for (uint32_t i = 0; i < tracked; i++) {
        const WatchTex *w = watch_at(i);
        if (!w) {
            continue;
        }
        uint32_t s = watch_state(w);
        for (uint32_t b = 0; b < WATCH_BITS; b++) {
            have[b] += (s >> b) & 1;
        }
        /* The CPU can see it, so data there at init was converted then and
           flushed data at the flush. A change with neither went unnoticed. */
        missed += w->cpu && (s & (WATCH_CHANGED | WATCH_FLUSHED | WATCH_COPIED |
                                  WATCH_TEX_WRITE)) == WATCH_CHANGED;
    }
    if (missed) {
        ONCE("NVN: %u packaged texture(s) that the CPU can write got new data after "
             "nvnTextureInitialize and no flush: that data stays in the tiling of the Switch 2 "
             "and looks wrong",
             missed);
    }
    O2N_INFO("NVN: watched textures (%s): %u made, %u of them followed; no data at init %u; "
             "registered %u, with new data by then %u; new data at some check %u; flushed by "
             "the game %u; written by a GPU buffer copy %u, by a texture copy or WriteTexels %u",
             why, __atomic_load_n(&g_watch_total, __ATOMIC_RELAXED), tracked, have[0], have[1],
             have[2], have[3], have[4], have[5], have[6]);
}

/* The fields of a new entry for t, whose first skip bytes are not to be
   read. */
static void watch_fill(WatchTex *w, const NvnTex *t, uint64_t skip)
{
    const NvnPool *p = t->pool;
    const NvnPoolHost *h = pool_at(p->slot);
    const bool visible = p->mem && !(p->flags & NVN_POOL_CPU_NO_ACCESS);
    skip = skip < t->storage_size ? skip : 0;
    w->tex = t->slot;
    w->gpu = t->gpu;
    w->pool = p->slot;
    w->serial = h ? __atomic_load_n(&h->serial, __ATOMIC_RELAXED) : 0;
    w->off = (uint64_t)t->off + skip;
    w->size = t->storage_size - skip;
    w->cpu = visible ? p->mem + w->off : NULL;
    w->sig = head_sig(w->cpu, w->size);
    w->state = w->cpu && !w->sig ? WATCH_EMPTY : 0;
}

static void watch_new_log(const NvnTex *t, const WatchTex *w)
{
    const NvnPool *p = t->pool;
    const char *memory = !w->cpu ? "not CPU-visible" : w->sig ? "filled" : "empty";
    O2N_INFO("NVN: watched texture %u: format 0x%x, %dx%d, %d levels, %s; at 0x%lx of pool %u "
             "(flags 0x%x), 0x%lx bytes, layout bytes %02x %02x; its memory is %s at init",
             t->slot, t->format, t->width, t->height, t->levels,
             t->has_layout ? "packaged" : "compressed", (unsigned long)t->off, p->slot, p->flags,
             (unsigned long)t->storage_size, t->layout[0], t->layout[1], memory);
}

/* nvnTextureInitialize of an asset texture. The first skip bytes of its
   storage are levels left out (tex_cut): given back, so not to be read. */
static void watch_add(const NvnTex *t, uint64_t skip)
{
    const uint32_t made = __atomic_add_fetch(&g_watch_total, 1, __ATOMIC_RELAXED);
    if (made % 4096 == 0 || made == 512 || made == 64) {
        watch_summary("so far");
    }
    if (!t->pool || t->pool->magic != NVN_POOL_MAGIC) {
        return;
    }
    const uint32_t place = __atomic_fetch_add(&g_watch_n, 1, __ATOMIC_RELAXED);
    if (place < WATCH_MAX) {
        WatchTex *const w = &g_watch[place];
        watch_fill(w, t, skip);
        /* Flushes look at the pool's mark, all others at `ready`. */
        __atomic_store_n(&g_watch_in_pool[pool_ix(w->pool)], 1, __ATOMIC_RELAXED);
        __atomic_store_n(&w->ready, 1, __ATOMIC_RELEASE);
        if (place < WATCH_LINES) {
            watch_new_log(t, w);
        }
    }
}

/* What the entry's storage begins with, copied by the status thread's own
   function: a plain read of lazy memory could fault there, and a map that
   fails waits for that same thread. NULL: not readable now. */
static const uint8_t *watch_head_copy(const WatchTex *w, int (*copy)(void *, const void *, size_t))
{
    static uint8_t head[SIG_BYTES] __attribute__((aligned(16))); /* one thread */
    return copy(head, w->cpu, watch_read_size(w)) == 0 ? head : NULL;
}

/* Has the start of entry i's storage changed since init? when and tick (the
   status check's number) go into the line. copy: the status thread's, which
   tries again at the next status; NULL on a thread of the game. */
static void watch_check(WatchTex *w, uint32_t i, const char *when, uint32_t tick,
                        int (*copy)(void *, const void *, size_t))
{
    if (!w->cpu || (watch_state(w) & WATCH_CHANGED)) {
        return;
    }
    const uint8_t *p = copy ? watch_head_copy(w, copy) : w->cpu;
    const bool news = p && head_sig(p, w->size) != w->sig && watch_set(w, WATCH_CHANGED);
    if (news && i < WATCH_LINES) {
        O2N_INFO("NVN: watched texture %u has changed since its init (%s, status tick %u): %08x "
                 "%08x %08x %08x | +32: %08x %08x | +64: %08x %08x",
                 w->tex, when, tick, o2n_rd32(p), o2n_rd32(p + 4), o2n_rd32(p + 8),
                 o2n_rd32(p + 12), o2n_rd32(p + 32), o2n_rd32(p + 36), o2n_rd32(p + 64),
                 o2n_rd32(p + 68));
    }
}

/* What watched textures an event is about: those of texture slot id, or those
   with storage in [lo, hi), counted in pool id or in GPU addresses. */
typedef struct {
    enum { WATCH_OF_TEX, WATCH_IN_POOL, WATCH_AT_GPU } by;
    uint32_t id;
    uint64_t lo, hi;
} WatchEvent;

static inline bool watch_hit(const WatchTex *w, const WatchEvent *ev)
{
    uint64_t start = w->gpu;
    switch (ev->by) {
    case WATCH_OF_TEX:
        return w->tex == ev->id;
    case WATCH_IN_POOL:
        if (w->pool != ev->id) {
            return false;
        }
        start = w->off;
        break;
    case WATCH_AT_GPU:
        if (!start) {
            return false; /* it has no address */
        }
        break;
    }
    return ev->lo < start + w->size && start < ev->hi;
}

/* The next entry after w (NULL: from the first on) that the event is about
   and that did not have this state bit; it has now. NULL if none is left. */
static inline WatchTex *watch_next(const WatchTex *w, const WatchEvent *ev, uint32_t bit)
{
    const uint32_t n = watch_count();
    for (uint32_t i = w ? (uint32_t)(w - g_watch) + 1 : 0; i < n; i++) {
        WatchTex *e = watch_at(i);
        if (e && watch_hit(e, ev) && watch_set(e, bit)) {
            return e;
        }
    }
    return NULL;
}

/* Whether the entry has log lines of its own. */
static bool watch_logged(const WatchTex *w)
{
    return w < &g_watch[WATCH_LINES];
}

/* Texture slot tex goes into a texture pool. */
static void watch_registered(uint32_t tex)
{
    const WatchEvent ev = {.by = WATCH_OF_TEX, .id = tex};
    for (WatchTex *w = NULL; (w = watch_next(w, &ev, WATCH_REGISTERED)) != NULL;) {
        const uint32_t i = (uint32_t)(w - g_watch), before = watch_state(w);
        watch_check(w, i, "at its first registration",
                    __atomic_load_n(&g_watch_ticks, __ATOMIC_RELAXED), NULL);
        if (watch_state(w) & ~before & WATCH_CHANGED) {
            watch_set(w, WATCH_REG_FILLED); /* between its init and now */
        } else if (watch_logged(w)) {
            const char *storage = "as at init";
            if (!w->cpu) {
                storage = "not CPU-visible";
            } else if (before & WATCH_CHANGED) {
                storage = "changed before";
            }
            O2N_INFO("NVN: watched texture %u registered; storage %s", tex, storage);
        }
        if (i == 15) {
            watch_summary("16 tracked registered");
        }
    }
}

/* The game flushes n bytes of pool p at off. */
static void watch_flushed(const NvnPool *p, int64_t off, size_t n)
{
    if (!p || !__atomic_load_n(&g_watch_in_pool[pool_ix(p->slot)], __ATOMIC_RELAXED)) {
        return;
    }
    const WatchEvent ev = {WATCH_IN_POOL, p->slot, (uint64_t)off, (uint64_t)off + n};
    for (WatchTex *w = NULL; (w = watch_next(w, &ev, WATCH_FLUSHED)) != NULL;) {
        if (watch_logged(w)) {
            O2N_INFO("NVN: watched texture %u: a flush by the game covers it (written by the CPU)",
                     w->tex);
        }
    }
}

/* A buffer copy or clear of n bytes at GPU address dst. */
static void watch_copied(uint64_t dst, size_t n)
{
    const WatchEvent ev = {.by = WATCH_AT_GPU, .lo = dst, .hi = dst + n};
    for (WatchTex *w = NULL; (w = watch_next(w, &ev, WATCH_COPIED)) != NULL;) {
        if (watch_logged(w)) {
            O2N_INFO("NVN: watched texture %u: its storage is the target of a buffer copy on the "
                     "GPU (0x%lx bytes)",
                     w->tex, (unsigned long)n);
        }
    }
}

/* --- Switch 2 tiled data the CPU writes --------------------------------------------
 *
 * The game's asset files are tiled for the Switch 2. Its GOBs are those of
 * the X1 except that offset bits 5 and 6 trade places: in every 128 bytes the
 * 32-byte chunks at +32 and +64 are swapped (known from an emulator's decoder,
 * NativeGobOffset). Block heights and level offsets are taken to be the same,
 * as the runtime gives textures NVN's block heights. The game writes such data
 * straight into a texture's storage and flushes it, so the runtime swaps the
 * chunks there, in place.
 *
 * Who is converted: block-linear textures the CPU can reach that are not
 * render targets (COMPRESSIBLE, DISPLAY). Each is a candidate from
 * nvnTextureInitialize until all its storage is converted, the GPU writes it
 * (copy, WriteTexels, render target or image binding) or it is finalized.
 *
 * When, at a flush (tiled_flush): the part of the storage it covers. The
 * candidate keeps the range done, so no byte is swapped twice. A part where
 * the swap changes nothing (zeros, say) does not count as done.
 * When, at init (tiled_init): asset textures whose storage has data already;
 * the game may never flush it again. All of it at once.
 *
 * Swapping is its own inverse, so data converted once must not be taken for
 * new data. After a whole conversion the storage gets a mark (TiledMark). A
 * candidate converted at init keeps it, so that a later flush of the same
 * data does nothing and a flush of rewritten data converts it. And a table by
 * CPU address (g_done) keeps it past the texture's life, for textures made
 * again over the same memory, also through another pool. Conversions by
 * flushes are noted there too: a game may load a texture several times into
 * one place (make it, write the file, flush). The init then finds the old
 * converted copy and leaves it, and the flush sees the new one by the mark.
 *
 * Levels left out at the start of the storage (texture_size, tex_cut) are
 * never read or converted: their memory is given back, and a read would map
 * it again as zeros. Candidates and the table still know where the whole
 * storage starts, so that textures over the same memory find each other. */

#define TILED_MAX 4096u
#define TILED_LINES 8u       /* log lines of the common events */
#define TILED_LINES_RARE 32u /* and of the rarer ones */

/* How converted storage reads. Samples alone cannot tell it from the same
   data written again in Switch 2 order where the two chunks of a unit are
   equal (flat colour), so up to two pairs of words that do differ are kept
   too: written again, they read the other way round. Without any such pair
   the swap changes nothing, and the mark never matches (mark_holds). */
#define MARK_NONE 0xFFFFFFFFu
typedef struct {
    uint32_t at;   /* word index of a word in a chunk at +32; MARK_NONE: no pair */
    uint32_t a, b; /* that word, and the one 32 bytes on */
} MarkPair;
typedef struct {
    uint64_t sig; /* spread_sig */
    MarkPair first, second;
} TiledMark;

typedef struct {
    uint32_t tex, pool;
    uint64_t base;     /* pool offset of the whole storage */
    uint64_t off, end; /* the part to convert: from the first level kept */
    uint64_t lo, hi;   /* the range already done, empty if lo == hi */
    uint64_t gpu;
    bool at_init; /* done at init, and mark is how it was left */
    bool found;   /* by an earlier texture: this one's init changed nothing */
    TiledMark mark;
} TiledTex;

/* Storage converted whole: a hash table by address, with DONE_WAYS places
   for each. */
#define DONE_MAX 16384u
#define DONE_WAYS 8u
typedef struct {
    uint64_t cpu;        /* the storage's start, 0: free */
    uint32_t size, skip; /* of which skip bytes are levels left out */
    uint32_t stamp;      /* order of the notes */
    bool flush;          /* by flushes, not at an init */
    TiledMark mark;      /* of the bytes from skip on */
} TiledDone;

/* All under g_tiled_lock, except where a flush looks whether there is
   anything to do (g_tiled_n, g_tiled_in_pool): a game may have thousands of
   candidates and flush buffers all the time. */
static O2nSpin g_tiled_lock = O2N_SPIN_INIT;
static TiledTex g_tiled[TILED_MAX];
static uint32_t g_tiled_n;
static uint16_t g_tiled_in_pool[NVN_MAX_POOLS + 1]; /* candidates, by pool_ix */
static TiledDone g_done[DONE_MAX];
static uint32_t g_done_stamp;
static struct {
    uint64_t made, whole, partial, bytes, gpu_wrote, full, split, alias, copies;
    /* and at init */
    uint64_t init, init_bytes, init_grown, init_big, found, found_rewritten, took_over, overlaps,
        flushed_same, rewritten, flush_noted;
} g_tiled_stat;

/* Whether p can be read without bringing back memory: a touch of lazy memory
   never mapped, or of a chunk given back, maps it as zeros. */
static bool page_mapped(const void *p)
{
    uint64_t a = (uint64_t)(uintptr_t)p;
    if (o2n_commit_inside(&g_o2n_commit, a) && !o2n_commit_mapped(&g_o2n_commit, a)) {
        return false;
    }
    return !o2n_nvn_gb_out(a);
}

/* Trades the chunks at +32 and +64 of every whole 128 bytes; whether that
   changed anything. */
static bool swap_chunks(uint8_t *p, uint64_t n)
{
    uint64_t differ = 0;
    for (uint64_t *unit = (uint64_t *)p; n >= 128; unit += 16, n -= 128) {
        for (int i = 4; i < 8; i++) {
            uint64_t first = unit[i], second = unit[i + 4];
            unit[i] = second;
            unit[i + 4] = first;
            differ |= first ^ second;
        }
    }
    __asm__ volatile("dsb sy" ::: "memory");
    return differ != 0;
}

/* spread_sig reads SPREAD_N pieces, evenly spread from the first to the last
   bytes, so that a write over any large part of the storage shows. */
#define SPREAD_N 16u
#define SPREAD_BYTES 512u

static uint64_t spread_at(uint64_t n, uint32_t i)
{
    return (n - SPREAD_BYTES) * i / (SPREAD_N - 1) & ~127ull;
}

/* A signature of n bytes of storage, 0 if all it reads is zero. */
static uint64_t spread_sig(const uint8_t *p, uint64_t n)
{
    if (n <= SIG_BYTES) {
        return head_sig(p, n);
    }
    uint64_t sig = 0, seen = 0;
    for (uint32_t i = 0; i < SPREAD_N; i++) {
        uint64_t piece = head_sig(p + spread_at(n, i), SPREAD_BYTES);
        seen |= piece;
        sig = (sig ^ piece) * 0x9E3779B97F4A7C15ull + i + 1;
        sig ^= sig >> 29;
    }
    return !seen ? 0 : sig ? sig : 1;
}

/* Whether all that spread_sig would read is mapped (page_mapped). */
static bool spread_mapped(const uint8_t *p, uint64_t n)
{
    if (n <= SIG_BYTES) {
        return n && page_mapped(p) && page_mapped(p + n - 1);
    }
    for (uint32_t i = 0; i < SPREAD_N; i++) {
        const uint8_t *piece = p + spread_at(n, i);
        if (!page_mapped(piece) || !page_mapped(piece + SPREAD_BYTES - 1)) {
            return false;
        }
    }
    return true;
}

/* The first pair of words from byte `from` on (a multiple of 128) that differ
   between a unit's two chunks; at is MARK_NONE if there is none. Pages that
   are not mapped are left out. */
static MarkPair mark_pair(const uint8_t *p, uint64_t n, uint64_t from)
{
    const uint8_t *unit = p + from;
    const uint8_t *const end = p + (n & ~127ull);
    while (unit < end) {
        const uint64_t rest = 0x1000 - ((uintptr_t)unit & 0xFFF), left = (uint64_t)(end - unit);
        const uint8_t *const stop = unit + (rest < left ? rest : left);
        for (unit = page_mapped(unit) ? unit : stop; unit < stop; unit += 128) {
            const volatile uint32_t *const w = (const volatile uint32_t *)unit;
            for (uint32_t k = 8; k < 16; k++) {
                const uint32_t a = w[k], b = w[k + 8];
                if (a != b) {
                    return (MarkPair){.at = (uint32_t)((uint64_t)(unit - p) / 4) + k, a, b};
                }
            }
        }
    }
    return (MarkPair){.at = MARK_NONE};
}

/* Whether the n bytes at p still have that pair. */
static bool pair_holds(const MarkPair *m, const uint8_t *p, uint64_t n)
{
    const uint64_t at = (uint64_t)m->at * 4;
    const volatile uint32_t *const w = (const volatile uint32_t *)(p + at);
    return at + 36 <= n && page_mapped(p + at) && w[0] == m->a && w[8] == m->b;
}

/* Marks n bytes of converted storage: one pair from the start on, and one
   from the middle on unless the first is there already. */
static void mark_take(TiledMark *m, const uint8_t *p, uint64_t n)
{
    const uint64_t middle = (n / 2) & ~127ull;
    m->sig = spread_sig(p, n);
    m->first = mark_pair(p, n, 0);
    m->second = (uint64_t)m->first.at * 4 < middle ? mark_pair(p, n, middle)
                                                   : (MarkPair){.at = MARK_NONE};
}

/* Whether n bytes of storage still are what the mark was taken from. A mark
   without a pair says no: converting that data again changes nothing, and
   newer data between the samples is not missed. */
static bool mark_holds(const TiledMark *m, const uint8_t *p, uint64_t n)
{
    return m->first.at != MARK_NONE && spread_sig(p, n) == m->sig && pair_holds(&m->first, p, n) &&
           (m->second.at == MARK_NONE || pair_holds(&m->second, p, n));
}

static TiledDone *done_way(uint64_t cpu, uint32_t way)
{
    uint32_t hash = (uint32_t)(((cpu >> 7) * 0x9E3779B97F4A7C15ull) >> 40);
    return &g_done[(hash + way) % DONE_MAX];
}

/* How readily a place in the table is given up: the older its note, the
   sooner, and a free one before any. Lock held. */
static uint64_t done_spare(const TiledDone *d)
{
    return d->cpu ? g_done_stamp - d->stamp : UINT64_MAX;
}

/* Notes storage converted whole, over the note there is of the same storage
   if there is one. Lock held. */
static void done_note(uint64_t cpu, uint64_t size, uint64_t skip, const TiledMark *m, bool flush)
{
    if (!cpu || size > UINT32_MAX || skip >= size) {
        return;
    }
    TiledDone *place = done_way(cpu, 0);
    for (uint32_t way = 0; way < DONE_WAYS; way++) {
        TiledDone *d = done_way(cpu, way);
        if (d->cpu == cpu && d->size == size && d->skip == skip) {
            place = d;
            break;
        }
        if (done_spare(d) > done_spare(place)) {
            place = d;
        }
    }
    place->cpu = cpu;
    place->size = (uint32_t)size;
    place->skip = (uint32_t)skip;
    place->stamp = g_done_stamp++;
    place->flush = flush;
    place->mark = *m;
}

/* The longest note of data converted before that still is at cpu, in the room
   bytes the pool has from there; NULL: none. It may be of a texture with fewer
   or more levels over the same data. Lock held. */
static const TiledDone *done_longest(const uint8_t *cpu, uint64_t room)
{
    const TiledDone *best = NULL;
    for (uint32_t way = 0; way < DONE_WAYS; way++) {
        const TiledDone *const d = done_way((uint64_t)(uintptr_t)cpu, way);
        if (d->cpu != (uint64_t)(uintptr_t)cpu || d->size > room || d->skip >= d->size ||
            (best && d->size <= best->size)) {
            continue;
        }
        const uint8_t *const kept = cpu + d->skip;
        const uint64_t n = d->size - d->skip;
        if (spread_mapped(kept, n) && mark_holds(&d->mark, kept, n)) {
            best = d;
        }
    }
    return best;
}

/* The candidates. Each has its number (from 1 on) in its texture's record,
   which is 0 for a texture that is none. A texture that is made or drawn into
   looks there without the lock: 0 is final for it, anything else is not. */

static void tiled_number(const TiledTex *e, uint32_t number)
{
    NvnTexHost *const h = nvn_tex_host(e->tex);
    if (h) {
        __atomic_store_n(&h->tiled, (uint16_t)number, __ATOMIC_RELAXED);
    }
}

/* e is a candidate no more, and the last one takes its place. Lock held. */
static void tiled_remove(TiledTex *e)
{
    const TiledTex *const last = &g_tiled[--g_tiled_n];
    tiled_number(e, 0);
    __atomic_fetch_sub(&g_tiled_in_pool[pool_ix(e->pool)], 1, __ATOMIC_RELAXED);
    if (e != last) {
        *e = *last;
        tiled_number(e, (uint32_t)(e - g_tiled) + 1);
    }
}

/* The candidate of a texture slot, NULL: it has none. Lock held. */
static TiledTex *tiled_of(uint32_t tex)
{
    const NvnTexHost *const h = nvn_tex_host(tex);
    const uint32_t number = h ? __atomic_load_n(&h->tiled, __ATOMIC_RELAXED) : 0;
    return number ? &g_tiled[number - 1] : NULL;
}

/* The candidate whose storage starts at that offset of a pool, NULL if there
   is none. Lock held. */
static TiledTex *tiled_at(uint32_t pool, uint64_t base)
{
    for (TiledTex *e = g_tiled; e < &g_tiled[g_tiled_n]; e++) {
        if (e->pool == pool && e->base == base) {
            return e;
        }
    }
    return NULL;
}

/* Whether the CPU can write this texture's data in Switch 2 order. */
static bool tiled_layout(const NvnTex *t)
{
    return t->target != NVN_TARGET_BUFFER && t->off >= 0 && !(t->off & 127) &&
           !(t->flags & (NVN_TEX_LINEAR | NVN_TEX_LINEAR_RENDER_TARGET | NVN_TEX_COMPRESSIBLE |
                         NVN_TEX_DISPLAY));
}

/* Whether t, but for skip bytes, is whole units in memory the CPU sees. */
static bool tiled_reachable(const NvnTex *t, uint64_t skip)
{
    const NvnPool *const p = t->pool;
    return p && p->magic == NVN_POOL_MAGIC && p->mem && !(p->flags & NVN_POOL_CPU_NO_ACCESS) &&
           skip < t->storage_size && !((t->storage_size | skip) & 127);
}

/* Whether the candidate `old` makes room for a new texture from the same start
   on to `end`, whose init converts what is new: if old was done at its own
   init and is shorter, or the game wrote something else there since. Lock
   held. */
static bool tiled_outdated(const TiledTex *old, const uint8_t *mem, uint64_t end)
{
    return old->at_init &&
           (old->end < end || !mark_holds(&old->mark, mem + old->off, old->end - old->off));
}

/* A texture was made, with skip bytes of levels left out: whether it is a
   candidate now. init: if so, tiled_init runs for it next (asset_tex). */
static bool tiled_add(const NvnTex *t, bool init, uint64_t skip)
{
    if (!nvn_tex_host(t->slot) || !tiled_layout(t) || !tiled_reachable(t, skip)) {
        return false;
    }
    const uint32_t pool = t->pool->slot;
    const uint64_t base = (uint64_t)t->off, end = base + t->storage_size;
    o2n_spin_lock(&g_tiled_lock);
    /* Of two over one storage only one converts it, mostly the first. The new
       one cannot without its init: a later flush would then swap back what
       the first had done. */
    TiledTex *const old = tiled_at(pool, base);
    const bool ours = !old || (init && tiled_outdated(old, t->pool->mem, end));
    if (!ours) {
        g_tiled_stat.alias++;
    } else {
        if (old) {
            g_tiled_stat.took_over++;
            tiled_remove(old);
        } else if (g_tiled_n == TILED_MAX) {
            g_tiled_stat.full++;
            tiled_remove(&g_tiled[0]);
        }
        TiledTex *const e = &g_tiled[g_tiled_n++];
        *e = (TiledTex){.tex = t->slot, .pool = pool, .base = base, .gpu = t->gpu};
        e->off = base + skip;
        e->end = end;
        __atomic_fetch_add(&g_tiled_in_pool[pool_ix(pool)], 1, __ATOMIC_RELAXED);
        g_tiled_stat.made++;
        tiled_number(e, g_tiled_n);
    }
    o2n_spin_unlock(&g_tiled_lock);
    return ours;
}

/* Another candidate done at its init over a part of e's storage, from another
   start; NULL if there is none. Lock held. */
static const TiledTex *tiled_overlap(const TiledTex *e)
{
    for (const TiledTex *o = g_tiled; o < &g_tiled[g_tiled_n]; o++) {
        if (o->at_init && o->pool == e->pool && o->off != e->off && o->off < e->end &&
            e->off < o->end) {
            return o;
        }
    }
    return NULL;
}

/* Puts candidate e, whose storage is at mem with room bytes of pool from there
   on, in the Switch 1 order, but for the part an earlier texture converted.
   Says how that went, for the log. Lock held. */
static const char *tiled_init_convert(TiledTex *e, uint8_t *mem, uint64_t room)
{
    const uint64_t size = e->end - e->base, skip = e->off - e->base;
    const TiledDone *const done = done_longest(mem, room);
    const uint64_t before = done ? done->size : 0;
    const char *how;
    e->found = before >= size;
    if (e->found) {
        g_tiled_stat.found++;
        how = done->flush ? "not touched: an earlier flush had converted it"
                          : "not touched: an earlier init had converted it";
    } else {
        const uint64_t from = before > skip ? before : skip;
        const bool changed = swap_chunks(mem + from, size - from);
        dcache_flush(mem + from, size - from);
        g_tiled_stat.init++;
        g_tiled_stat.init_bytes += size - from;
        g_tiled_stat.init_grown += before != 0;
        how = before    ? "converted past the part converted before"
              : changed ? "converted there"
                        : "converted there, which changed nothing";
    }
    mark_take(&e->mark, mem + skip, size - skip);
    if (!e->found) {
        done_note((uint64_t)(uintptr_t)mem, size, skip, &e->mark, false);
    }
    e->at_init = true;
    e->lo = e->off; /* all of it is done */
    e->hi = e->end;
    return how;
}

/* Whether that gets a line: the first conversions (the self-test's are among
   them), then some of 512 KiB or more. Lock held. */
static bool tiled_init_due(bool found, uint64_t size)
{
    if (found) {
        return g_tiled_stat.found <= TILED_LINES_RARE;
    }
    if (g_tiled_stat.init <= TILED_LINES) {
        return true;
    }
    return size >= 0x80000 && ++g_tiled_stat.init_big <= TILED_LINES_RARE;
}

/* Converts what the storage of a new candidate (tiled_add) holds at
   nvnTextureInitialize, but for the part an earlier texture converted: that
   counts to its end, levels it left out included, as they are given back.
   A candidate done at its init that overlaps this one from another start is
   only reported. */
static void tiled_init(const NvnTex *t, uint64_t skip)
{
    const NvnPool *p = t->pool;
    const uint64_t off = (uint64_t)t->off, size = t->storage_size;
    uint8_t *const mem = p->mem + off;
    if (skip >= size || !head_sig(mem + skip, size - skip)) {
        return; /* empty: the data comes later, with a flush */
    }
    const char *how = NULL; /* for the lines, which are written without the lock */
    uint64_t other_off = 0, other_end = 0;
    uint32_t other = 0;
    o2n_spin_lock(&g_tiled_lock);
    TiledTex *const e = tiled_of(t->slot);
    if (e) {
        how = tiled_init_convert(e, mem, p->size - off);
        const TiledTex *const o = tiled_overlap(e);
        if (o && ++g_tiled_stat.overlaps <= TILED_LINES) {
            other = o->tex;
            other_off = o->off;
            other_end = o->end;
        }
        how = tiled_init_due(e->found, size) ? how : NULL;
    }
    o2n_spin_unlock(&g_tiled_lock);

    if (how) {
        O2N_INFO("NVN: texture %u (format 0x%x, %dx%d, %d levels) came with Switch 2 tiled data "
                 "at its init (pool %u + 0x%lx, 0x%lx bytes): %s",
                 t->slot, t->format, t->width, t->height, t->levels, p->slot, (unsigned long)off,
                 (unsigned long)size, how);
    }
    if (other) {
        O2N_INFO("NVN: textures %u (pool %u + 0x%lx..0x%lx) and %u (+ 0x%lx..0x%lx) share memory "
                 "and both brought data at their init; what still was the other's data there was "
                 "converted a second time",
                 t->slot, p->slot, (unsigned long)off, (unsigned long)(off + size), other,
                 (unsigned long)other_off, (unsigned long)other_end);
    }
}

/* The texture is finalized, or the GPU writes it (gpu_write). */
static void tiled_drop(const NvnTex *t, bool gpu_write)
{
    const NvnTexHost *h = t && t->magic == NVN_TEX_MAGIC ? nvn_tex_host(t->slot) : NULL;
    if (h && __atomic_load_n(&h->tiled, __ATOMIC_RELAXED)) { /* it was a candidate just now */
        o2n_spin_lock(&g_tiled_lock);
        TiledTex *const e = tiled_of(t->slot);
        if (e) {
            tiled_remove(e);
            g_tiled_stat.gpu_wrote += gpu_write;
        }
        o2n_spin_unlock(&g_tiled_lock);
    }
}

/* What the log lines say about a candidate's texture. */
typedef struct {
    uint32_t format, width, height;
} TiledShape;

static TiledShape tiled_shape(const TiledTex *e)
{
    const NvnTexHost *h = nvn_tex_host(e->tex);
    return h ? (TiledShape){h->format, h->width, h->height} : (TiledShape){0};
}

/* A flush over a candidate converted at init: counts whether it still holds
   what the init left there (same), or the game wrote it again. Lock held. */
static void tiled_flush_note(const TiledTex *e, bool same)
{
    const TiledShape s = tiled_shape(e);
    if (same && ++g_tiled_stat.flushed_same <= TILED_LINES_RARE) {
        O2N_INFO("NVN: texture %u (format 0x%x, %ux%u; pool %u + 0x%lx, 0x%lx bytes): the game "
                 "flushed it, but the data is still that from its init%s, so it is left alone",
                 e->tex, s.format, s.width, s.height, e->pool, (unsigned long)e->base,
                 (unsigned long)(e->end - e->base), e->found ? " (found converted there)" : "");
    }
    g_tiled_stat.rewritten += !same;
    if (!same && e->found && ++g_tiled_stat.found_rewritten <= TILED_LINES_RARE) {
        O2N_INFO("NVN: texture %u (format 0x%x, %ux%u; pool %u + 0x%lx): it was already converted "
                 "at init, and the game wrote new data before the flush: that is converted now",
                 e->tex, s.format, s.width, s.height, e->pool, (unsigned long)e->base);
    }
}

static bool swap_range(uint8_t *mem, uint64_t from, uint64_t to)
{
    return from < to && swap_chunks(mem + from, to - from);
}

/* Converts [a, b) of the pool, a part of e's storage in whole units, but for
   what is done already; whether that changed anything. Lock held. */
static bool tiled_convert(TiledTex *e, uint8_t *mem, uint64_t a, uint64_t b)
{
    const uint64_t lo = e->lo, hi = e->hi;
    if (lo == hi) { /* nothing is done yet */
        if (!swap_range(mem, a, b)) {
            return false;
        }
    } else {
        const bool front = swap_range(mem, a, b < lo ? b : lo);
        const bool back = swap_range(mem, a > hi ? a : hi, b);
        if (!front && !back) {
            return false;
        }
        if (a <= hi && lo <= b) {
            a = a < lo ? a : lo;
            b = b > hi ? b : hi;
        } else {
            /* There is a gap, and only one range is kept: the larger. A later
               flush over the other part would swap it back; counted. */
            g_tiled_stat.split++;
            if (b - a <= hi - lo) {
                return true;
            }
        }
    }
    e->lo = a;
    e->hi = b;
    return true;
}

/* All of candidate e's storage was converted by flushes, the last of them
   over [lo, hi): that is noted, for later textures. Lock held. */
static void tiled_flushed_whole(TiledTex *e, const uint8_t *mem, uint64_t lo, uint64_t hi)
{
    const uint64_t skip = e->off - e->base, size = e->end - e->base;
    if (g_tiled_stat.whole++ < TILED_LINES) {
        const TiledShape s = tiled_shape(e);
        O2N_INFO("NVN: the game flushed texture %u (format 0x%x, %ux%u) in the Switch 2's tiling, "
                 "so it was converted (pool %u offset 0x%lx, 0x%lx bytes; flush 0x%lx + 0x%lx)",
                 e->tex, s.format, s.width, s.height, e->pool, (unsigned long)e->off,
                 (unsigned long)(size - skip), (unsigned long)lo, (unsigned long)(hi - lo));
    }
    mark_take(&e->mark, mem + e->off, size - skip);
    done_note((uint64_t)(uintptr_t)(mem + e->base), size, skip, &e->mark, true);
    g_tiled_stat.flush_noted++;
}

/* A flush over [lo, hi) of the pool, which touches candidate e. True if e is
   through: all of it is converted, or is still as its init left it. Lock
   held. */
static bool tiled_flush_one(TiledTex *e, const NvnPool *p, uint64_t lo, uint64_t hi)
{
    uint8_t *const mem = p->mem;
    if (e->at_init) {
        const bool same = mark_holds(&e->mark, mem + e->off, e->end - e->off);
        tiled_flush_note(e, same);
        if (same) {
            return true;
        }
        e->at_init = e->found = false; /* from here on like any other */
        e->lo = e->hi = 0;
    }
    /* The part of the storage, in whole units counted from its start. */
    const uint64_t first = lo > e->off ? (lo - e->off) & ~127ull : 0;
    const uint64_t stop = hi < e->end ? hi : e->end;
    const uint64_t a = e->off + first, b = e->off + ((stop - e->off + 127) & ~127ull);
    const bool changed = tiled_convert(e, mem, a, b);
    g_tiled_stat.bytes += changed ? b - a : 0;
    if (e->lo == e->off && e->hi == e->end) {
        tiled_flushed_whole(e, mem, lo, hi);
        return true;
    }
    if (changed && g_tiled_stat.partial++ < TILED_LINES) {
        O2N_INFO("NVN: texture %u: only 0x%lx..0x%lx of its 0x%lx..0x%lx was flushed, and only "
                 "that is converted",
                 e->tex, (unsigned long)a, (unsigned long)b, (unsigned long)e->off,
                 (unsigned long)e->end);
    }
    return false;
}

/* nvnMemoryPoolFlushMappedRange of [off, off + n) in p, before the flush
   itself: converts the part of each candidate's storage in it. */
static void tiled_flush(const NvnPool *p, int64_t off, size_t n)
{
    if (!__atomic_load_n(&g_tiled_n, __ATOMIC_RELAXED)) {
        return;
    }
    if (!p || p->magic != NVN_POOL_MAGIC || !p->mem || off < 0 || !n ||
        !__atomic_load_n(&g_tiled_in_pool[pool_ix(p->slot)], __ATOMIC_RELAXED)) {
        return;
    }
    const uint64_t lo = (uint64_t)off, hi = lo + n;
    o2n_spin_lock(&g_tiled_lock);
    for (uint32_t i = 0; i < g_tiled_n;) {
        TiledTex *const e = &g_tiled[i];
        const bool touched = e->pool == p->slot && lo < e->end && e->off < hi;
        if (touched && tiled_flush_one(e, p, lo, hi)) {
            tiled_remove(e); /* the last one is here now */
        } else {
            i++;
        }
    }
    o2n_spin_unlock(&g_tiled_lock);
}

/* A GPU buffer copy or clear of n bytes at dst. Tiled data that comes that
   way is not converted; the log says so, for the first candidate it hits. */
static void tiled_copied(uint64_t dst, size_t n)
{
    if (!__atomic_load_n(&g_tiled_n, __ATOMIC_RELAXED)) {
        return;
    }
    uint32_t told = 0; /* the texture to log */
    o2n_spin_lock(&g_tiled_lock);
    const TiledTex *e = g_tiled, *const end = &g_tiled[g_tiled_n];
    while (e < end && (!e->gpu || dst >= e->gpu + (e->end - e->off) || dst + n <= e->gpu)) {
        e++;
    }
    if (e < end && ++g_tiled_stat.copies <= TILED_LINES) {
        told = e->tex;
    }
    o2n_spin_unlock(&g_tiled_lock);
    if (told) {
        O2N_INFO("NVN: texture %u: the GPU copies a buffer of 0x%lx bytes into it; if that "
                 "is tiled as on a Switch 2 it will look wrong, for nothing converts it on "
                 "this way",
                 told, (unsigned long)n);
    }
}

/* Status thread: the counters, if textures were converted since the last
   time; at the stop if there ever was a candidate. */
static void tiled_summary(bool final)
{
    static uint64_t whole_seen, init_seen;
    o2n_spin_lock(&g_tiled_lock);
    __typeof__(g_tiled_stat) s = g_tiled_stat;
    uint32_t waiting = g_tiled_n;
    o2n_spin_unlock(&g_tiled_lock);
    uint64_t inits = s.init + s.found;
    bool news = s.whole != whole_seen || inits != init_seen;
    whole_seen = s.whole;
    init_seen = inits;
    if (final ? !s.made : !news) {
        return;
    }
    O2N_INFO("NVN: Switch 2 tiled CPU data: %lu textures may bring it; converted whole at a "
             "flush %lu (%lu MiB), not yet %u, GPU's own data %lu, no room in the list %lu; "
             "flushed in parts %lu, aliases %lu, GPU copies in %lu",
             (unsigned long)s.made, (unsigned long)s.whole, (unsigned long)(s.bytes >> 20),
             waiting, (unsigned long)s.gpu_wrote, (unsigned long)s.full, (unsigned long)s.split,
             (unsigned long)s.alias, (unsigned long)s.copies);
    /* In two lines: one holds O2N_LOG_LINE_MAX bytes. */
    O2N_INFO("NVN: tiled CPU data at init: %lu converted (%lu MiB, %lu from an earlier "
             "texture's end on), %lu already done, %lu took over, %lu overlaps; later flushes: "
             "%lu with the same data, %lu with new; %lu flush conversions noted",
             (unsigned long)s.init, (unsigned long)(s.init_bytes >> 20),
             (unsigned long)s.init_grown, (unsigned long)s.found, (unsigned long)s.took_over,
             (unsigned long)s.overlaps, (unsigned long)s.flushed_same,
             (unsigned long)s.rewritten, (unsigned long)s.flush_noted);
}

/* --- Switch 2 tiled data in pools the CPU may not touch -----------------------------
 *
 * A pool without CPU access is flushed when it is made, so the game puts the
 * data there first: it reads a texture file, makes a pool over it (flags 0x21,
 * say, often of just that size) and the texture in it. No flush ever comes, so
 * the data is converted at nvnTextureInitialize, before the texture gets its
 * memory block. Only asset textures: the GPU makes the contents of others. A
 * pool keeps the ranges it had converted, so that a second texture over one,
 * a view say, does not swap it back.
 *
 * Late data. Where the swap changed nothing (lazy memory never mapped, or
 * only zeros), the data may come later all the same. Such pages stay pending.
 * At every submit, before commands that may read the texture run, one unit of
 * a pending page of each texture is probed on the service thread. Once one
 * has unequal chunks, all the texture's pending pages are swapped; those that
 * change are done, and are cleaned from the CPU's caches, as the game does
 * not do that for a coherent Switch 2. The others can be tried again, as
 * nothing changed in them. Pages stop being pending when the GPU writes into
 * the storage through any texture (it tiles by itself), when the texture or
 * its pool is finalized, and when PEND_PROBES submits found nothing. Textures
 * that shaders may store to or the video decoder writes have none.
 * What this misses: the rest of a page the game had written in part when it
 * was swapped, and late data with only equal chunks, which reads the same but
 * is not cleaned. */

#define HIDDEN_MAX 4096u          /* converted ranges */
#define PEND_MAX 512u             /* textures with pending pages */
#define PEND_WORDS 8192u          /* 64-bit words of page bits, for all of them */
#define PEND_PROBES 4096u         /* submits without new data until one is given up */
#define PEND_SWEEP_BYTES 0x400000u /* swapped per submit at most */

/* All under g_hidden_lock. */
static O2nSpin g_hidden_lock = O2N_SPIN_INIT;

typedef struct {
    uint32_t pool, serial;
    uint64_t off, end;
} HiddenRange;
static HiddenRange g_hidden[HIDDEN_MAX];
static uint32_t g_hidden_n;
static uint64_t g_hidden_back_bytes; /* put back in Switch 2 order at pool finalize */
static uint32_t g_hidden_back_pools;

/* A texture with pending pages. Pages are those of the address space, so the
   first and the last may be partial; page i is bit i from word word0 on. */
typedef struct {
    uint8_t *base;
    uint64_t off, size;
    uint32_t id, tex, pool, serial;
    uint32_t word0, words;
    uint32_t pages, left;    /* pages in all; still pending */
    uint32_t cursor, probes; /* where the next probe looks; probes since new data */
    bool ready;              /* nocpu_convert is through */
    bool filling;            /* new data was seen: the sweep swaps its pages */
} PendTex;
static PendTex g_pend[PEND_MAX];
static uint32_t g_pend_n, g_pend_last_id;
static uint64_t g_pend_bits[PEND_WORDS];
static uint32_t g_pend_used; /* words in use, from the start */

/* Counters, relaxed atomics. */
static uint64_t g_hidden_tex, g_hidden_bytes, g_hidden_again, g_hidden_zero;
static struct {
    uint64_t made, late, late_bytes, gave_up, gave_up_pages, stopped, full;
} g_pend_stat;
static uint32_t g_pend_any; /* there was ever a texture with pending pages */

#define COUNT(c, n) __atomic_add_fetch(&(c), (n), __ATOMIC_RELAXED)
#define COUNTED(c) __atomic_load_n(&(c), __ATOMIC_RELAXED)

/* The bytes from p to the end of its page, at most n. */
static uint64_t page_rest(const void *p, uint64_t n)
{
    uint64_t rest = 0x1000 - ((uintptr_t)p & 0xFFF);
    return rest < n ? rest : n;
}

static uint8_t *pend_page(const PendTex *e, uint32_t i, uint64_t *len)
{
    uint64_t at = i ? ((uint64_t)i << 12) - ((uintptr_t)e->base & 0xFFF) : 0;
    *len = page_rest(e->base + at, e->size - at);
    return e->base + at;
}

static bool pend_bit(const PendTex *e, uint32_t i)
{
    return (g_pend_bits[e->word0 + i / 64] >> (i % 64)) & 1;
}

/* Entry i goes. Lock held. */
static void pend_remove(uint32_t i)
{
    uint32_t word0 = g_pend[i].word0;
    if (word0 + g_pend[i].words == g_pend_used) {
        g_pend_used = word0;
    }
    g_pend[i] = g_pend[--g_pend_n];
    if (!g_pend_n) {
        g_pend_used = 0;
    }
}

/* Closes the gaps removed entries left in g_pend_bits. Entries move down in
   the order of their words, so none lands on one that has not moved. Lock
   held. */
static void pend_pack(void)
{
    /* The entries by their first word. Mostly they are in that order: only a
       removal puts the last one elsewhere. The lock guards this too; it is not
       on the stack, which is a thread's of the game. */
    static uint16_t order[PEND_MAX];
    for (uint32_t i = 0; i < g_pend_n; i++) {
        uint32_t at = i;
        for (; at && g_pend[order[at - 1]].word0 > g_pend[i].word0; at--) {
            order[at] = order[at - 1];
        }
        order[at] = (uint16_t)i;
    }
    uint64_t *to = g_pend_bits;
    for (uint32_t k = 0; k < g_pend_n; k++) {
        PendTex *e = &g_pend[order[k]];
        const uint64_t *from = &g_pend_bits[e->word0];
        e->word0 = (uint32_t)(to - g_pend_bits);
        for (uint32_t left = e->words; left; left--) {
            *to++ = *from++;
            __asm__ volatile("" ::: "memory"); /* or it becomes a memmove call */
        }
    }
    g_pend_used = (uint32_t)(to - g_pend_bits);
}

/* Whether there is an entry free, and words of page bits for it. Lock held. */
static bool pend_room(uint32_t words)
{
    if (g_pend_used + words > PEND_WORDS) {
        pend_pack();
    }
    return g_pend_used + words <= PEND_WORDS && g_pend_n < PEND_MAX;
}

/* A new entry for the size bytes at base, no page pending yet: its id, 0 if
   there is no room. Lock held. */
static uint32_t pend_add(uint8_t *base, uint64_t off, uint64_t size, uint32_t pool,
                         uint32_t serial)
{
    const uint64_t in_page = (uintptr_t)base & 0xFFF;
    const uint32_t pages = (uint32_t)((in_page + size + 0xFFF) >> 12), words = (pages + 63) / 64;
    if (!pend_room(words)) {
        return 0;
    }
    g_pend_last_id++;
    g_pend_last_id += g_pend_last_id == 0; /* 0 says there is none */
    PendTex *const e = &g_pend[g_pend_n++];
    *e = (PendTex){.id = g_pend_last_id, .pool = pool, .serial = serial};
    e->base = base;
    e->off = off;
    e->size = size;
    e->pages = pages;
    e->words = words;
    e->word0 = g_pend_used;
    g_pend_used += words;
    o2n_memset(&g_pend_bits[e->word0], 0, words * sizeof(g_pend_bits[0]));
    return e->id;
}

/* The entry with that id, NULL if it was removed. Lock held. */
static PendTex *pend_find(uint32_t id)
{
    for (uint32_t i = 0; i < g_pend_n; i++) {
        if (g_pend[i].id == id) {
            return &g_pend[i];
        }
    }
    return NULL;
}

/* The texture of nocpu_convert's entry id got its slot; 0: it was not made,
   and the entry goes. */
static void nocpu_pend_bind(uint32_t id, uint32_t slot)
{
    if (!id) {
        return;
    }
    o2n_spin_lock(&g_hidden_lock);
    PendTex *e = pend_find(id);
    if (e && slot) {
        e->tex = slot;
    } else if (e) {
        pend_remove((uint32_t)(e - g_pend));
    }
    o2n_spin_unlock(&g_hidden_lock);
}

/* Stops the entries of texture slot tex, or with tex 0 those that touch
   [lo, hi) of the pool with this slot and serial (NULL: with any serial).
   Lock held. */
static void pend_stop(uint32_t tex, uint32_t pool, const uint32_t *serial, uint64_t lo,
                      uint64_t hi)
{
    for (uint32_t i = g_pend_n; i-- > 0;) {
        const PendTex *e = &g_pend[i];
        if (tex ? e->tex == tex
                : e->pool == pool && (!serial || e->serial == *serial) && lo < e->off + e->size &&
                      e->off < hi) {
            COUNT(g_pend_stat.stopped, 1);
            pend_remove(i);
        }
    }
}

/* The texture is finalized: its own pages stop being pending. Or the GPU
   writes it (by_storage): those of every texture over its storage. */
static void nocpu_pend_tex_gone(const NvnTex *t, bool by_storage)
{
    if (!t || !__atomic_load_n(&g_pend_any, __ATOMIC_RELAXED)) {
        return;
    }
    if (!by_storage) {
        if (t->slot) {
            o2n_spin_lock(&g_hidden_lock);
            pend_stop(t->slot, 0, NULL, 0, 0);
            o2n_spin_unlock(&g_hidden_lock);
        }
        return;
    }
    const NvnPoolHost *h = pool_host(t->pool);
    if (h && t->off >= 0) {
        uint64_t off = (uint64_t)t->off;
        o2n_spin_lock(&g_hidden_lock);
        pend_stop(0, t->pool->slot, &h->serial, off, off + t->storage_size);
        o2n_spin_unlock(&g_hidden_lock);
    }
}

/* nvnMemoryPoolFinalize: after this the sweep reads none of the pool's
   memory, and the game may free it. */
static void nocpu_pend_pool_gone(uint32_t pool)
{
    if (__atomic_load_n(&g_pend_any, __ATOMIC_RELAXED)) {
        o2n_spin_lock(&g_hidden_lock);
        pend_stop(0, pool, NULL, 0, UINT64_MAX);
        o2n_spin_unlock(&g_hidden_lock);
    }
}

/* The first converted range from number i on that is in the pool with this
   slot and serial; g_hidden_n if there is none. Lock held. */
static uint32_t hidden_next(uint32_t i, uint32_t pool, uint32_t serial)
{
    for (; i < g_hidden_n; i++) {
        const HiddenRange *r = &g_hidden[i];
        if (r->pool == pool && r->serial == serial) {
            break;
        }
    }
    return i;
}

/* Whether any texture's data was converted in that pool. */
static bool nocpu_pool_has(uint32_t pool, uint32_t serial)
{
    if (!COUNTED(g_hidden_tex)) {
        return false; /* in none */
    }
    o2n_spin_lock(&g_hidden_lock);
    const bool has = hidden_next(0, pool, serial) != g_hidden_n;
    o2n_spin_unlock(&g_hidden_lock);
    return has;
}

/* Room in g_hidden: forgets the ranges of pools that are gone. Lock held. */
static void hidden_compact(void)
{
    uint32_t kept = 0;
    for (uint32_t i = 0; i < g_hidden_n; i++) {
        const NvnPoolHost *h = &g_nvn.pools[g_hidden[i].pool - 1];
        if (__atomic_load_n(&h->used, __ATOMIC_RELAXED) && h->serial == g_hidden[i].serial) {
            g_hidden[kept++] = g_hidden[i];
        }
    }
    g_hidden_n = kept;
}

/* swap_chunks for memory whose mapping may turn uncached: lines the CPU
   still holds go to memory first, and the result after. */
static bool swap_through(uint8_t *p, uint64_t n)
{
    dcache_flush(p, n);
    bool changed = swap_chunks(p, n);
    dcache_flush(p, n);
    return changed;
}

/* The pending pages of a converted range, NULL if it has none. Lock held. */
static const PendTex *hidden_pend(const HiddenRange *r)
{
    for (const PendTex *e = g_pend; e < &g_pend[g_pend_n]; e++) {
        if (e->pool == r->pool && e->serial == r->serial && e->off == r->off) {
            return e;
        }
    }
    return NULL;
}

/* Swaps a converted range of the pool at mem back; how many bytes. Left alone
   is what was never swapped: pages without memory and pages still pending.
   Lock held. */
static uint64_t hidden_back(const HiddenRange *r, uint8_t *mem)
{
    const PendTex *const pend = hidden_pend(r);
    uint64_t back = 0;
    uint32_t page = 0;
    for (uint64_t at = r->off, len; at < r->end; at += len, page++) {
        len = page_rest(mem + at, r->end - at);
        const bool pending = pend && page < pend->pages && pend_bit(pend, page);
        if (!pending && page_mapped(mem + at)) {
            swap_through(mem + at, len);
            back += len;
        }
    }
    return back;
}

/* A pool is finalized, and its converted textures are turned back to the
   Switch 2's order. A console leaves the bytes alone, so a game can put a
   pool and textures there once more and rely on what is in memory; the init
   then converts it, and would spoil data that still was converted. Where the
   GPU wrote, the swap is wrong here but the next one takes it back. On the
   service thread, between the end of the pool's GPU blocks and the hashing or
   giving back of its memory (fin_keep); the sweep shares that thread and so
   cannot be in the middle of its work. */
void o2n_nvn_nocpu_pool_gone(uint32_t slot)
{
    const NvnPoolHost *h = pool_at(slot);
    if (!h || !COUNTED(g_hidden_tex)) {
        return;
    }
    uint8_t *const mem = h->cpu;
    const uint32_t serial = h->serial;
    uint64_t bytes = 0;
    o2n_spin_lock(&g_hidden_lock);
    const uint32_t ranges = g_hidden_n;
    g_hidden_n = 0;
    for (const HiddenRange *r = g_hidden; r < &g_hidden[ranges]; r++) {
        if (r->pool != slot || r->serial != serial) {
            g_hidden[g_hidden_n++] = *r;
        } else if (mem) {
            bytes += hidden_back(r, mem);
        }
    }
    pend_stop(0, slot, NULL, 0, UINT64_MAX);
    if (bytes) {
        g_hidden_back_bytes += bytes;
        g_hidden_back_pools++;
    }
    o2n_spin_unlock(&g_hidden_lock);
}

/* Looks at one unit of the next pending page: has it unequal chunks, that
   is, new data? Lock held. */
static bool pend_probe(PendTex *e)
{
    uint32_t i = e->cursor % e->pages, tried = 0;
    while (!pend_bit(e, i)) {
        if (++tried == e->pages) {
            return false;
        }
        i = i + 1 == e->pages ? 0 : i + 1;
    }
    e->cursor = i + 1;
    uint64_t len;
    const uint8_t *p = pend_page(e, i, &len);
    if (len < 128 || !page_mapped(p)) {
        return false;
    }
    const uint64_t *unit = (const uint64_t *)(p + (uint64_t)(e->probes * 7u) % (len / 128) * 128);
    uint64_t differ = 0;
    for (int k = 4; k < 8; k++) {
        differ |= unit[k] ^ unit[k + 4];
    }
    return differ != 0;
}

/* Swaps the entry's pending pages; false if it ran out of budget first. Lock
   held. */
static bool pend_exchange(PendTex *e, uint64_t *budget)
{
    for (uint32_t i = 0; i < e->pages; i++) {
        uint64_t size;
        uint8_t *p = pend_page(e, i, &size);
        bool todo = pend_bit(e, i) && page_mapped(p);
        if (todo && size > *budget) {
            return false;
        }
        if (todo) {
            *budget -= size;
            dcache_flush(p, size); /* what the GPU wrote, not an old line */
        }
        if (todo && swap_chunks(p, size)) {
            dcache_flush(p, size);
            g_pend_bits[e->word0 + i / 64] &= ~(1ull << (i % 64));
            e->left--;
            e->probes = 0;
            COUNT(g_pend_stat.late_bytes, size);
        }
    }
    return true;
}

/* One entry's turn at a submit; false when it is done with. Lock held. */
static bool pend_turn(PendTex *e, uint64_t *budget)
{
    const NvnPoolHost *h = &g_nvn.pools[e->pool - 1];
    if (!__atomic_load_n(&h->used, __ATOMIC_ACQUIRE) || h->serial != e->serial) {
        COUNT(g_pend_stat.stopped, 1);
        return false;
    }
    if (!e->filling) {
        if (++e->probes > PEND_PROBES) {
            COUNT(g_pend_stat.gave_up, 1);
            COUNT(g_pend_stat.gave_up_pages, e->left);
            return false;
        }
        e->filling = pend_probe(e);
    }
    if (e->filling && *budget) {
        /* Once through, what did not change waits for more data. */
        e->filling = !pend_exchange(e, budget);
        if (!e->left) {
            COUNT(g_pend_stat.late, 1);
            return false;
        }
    }
    return true;
}

/* Service thread, at each submit, before its commands run. */
void o2n_nvn_nocpu_sweep(void)
{
    if (!__atomic_load_n(&g_pend_any, __ATOMIC_RELAXED)) {
        return;
    }
    uint64_t budget = PEND_SWEEP_BYTES;
    o2n_spin_lock(&g_hidden_lock);
    for (uint32_t i = 0; i < g_pend_n;) {
        if (!g_pend[i].ready || pend_turn(&g_pend[i], &budget)) {
            i++;
        } else {
            pend_remove(i);
        }
    }
    o2n_spin_unlock(&g_hidden_lock);
}

static bool all_zero(const uint8_t *p, uint64_t n)
{
    const uint64_t *w = (const uint64_t *)p;
    uint64_t i = 0;
    while (i < n / 8 && !w[i]) {
        i++;
    }
    return i == n / 8;
}

/* Whether t is an asset texture whose storage, but for skip bytes, lies in a
   pool the CPU cannot see, tiled for a Switch 2. */
static bool hidden_wanted(const NvnTex *t, const NvnPoolHost *h, uint64_t skip, uint64_t size)
{
    const NvnPool *p = t->pool;
    const uint32_t hidden = p->flags & (NVN_POOL_CPU_NO_ACCESS | NVN_POOL_VIRTUAL);
    if (!h || !p->mem || hidden != NVN_POOL_CPU_NO_ACCESS || !asset_tex(t) || !tiled_layout(t)) {
        return false;
    }
    const uint64_t off = (uint64_t)t->off;
    return skip < size && off <= p->size && size <= p->size - off;
}

/* Enters [off, end) of t's pool, whose serial is given, as converted: from
   here on no other texture converts it. False if some of it was already, or
   there is no room for it. *pend: the id of its pending pages, 0 for none. */
static bool hidden_claim(const NvnTex *t, uint32_t serial, uint64_t off, uint64_t end,
                         uint32_t *pend)
{
    const NvnPool *p = t->pool;
    /* No pending pages where the GPU makes the data: textures shaders store
       to or the decoder writes, and pools that can give memory back. */
    const bool gpu_made = (t->flags & (NVN_TEX_IMAGE | NVN_TEX_VIDEO_DECODE)) ||
                          (p->flags & (NVN_POOL_PHYSICAL | NVN_POOL_COMPRESSIBLE));
    bool again = false, room = false;
    *pend = 0;
    o2n_spin_lock(&g_hidden_lock);
    for (uint32_t i = hidden_next(0, p->slot, serial); i < g_hidden_n && !again;
         i = hidden_next(i + 1, p->slot, serial)) {
        again = off < g_hidden[i].end && g_hidden[i].off < end;
    }
    if (again) {
        COUNT(g_hidden_again, 1);
    } else {
        if (g_hidden_n == HIDDEN_MAX) {
            hidden_compact();
        }
        room = g_hidden_n < HIDDEN_MAX;
    }
    if (room) {
        g_hidden[g_hidden_n++] =
            (HiddenRange){.pool = p->slot, .serial = serial, .off = off, .end = end};
        if (!gpu_made) {
            *pend = pend_add(p->mem + off, off, end - off, p->slot, serial);
            if (!*pend) {
                COUNT(g_pend_stat.full, 1);
            }
        }
    }
    o2n_spin_unlock(&g_hidden_lock);
    if (!again && !room) {
        ONCE("NVN: the list of textures tiled for a Switch 2 in pools the CPU cannot see is full "
             "(%u): others are left unconverted",
             HIDDEN_MAX);
    }
    return room;
}

/* More pending pages of entry id: `bits` in its word number `word`. The entry
   is looked up each time: it may have gone (a GPU write, a finalize) and its
   words may have moved. */
static void pend_mark(uint32_t id, uint32_t word, uint64_t bits)
{
    o2n_spin_lock(&g_hidden_lock);
    const PendTex *e = pend_find(id);
    if (e) {
        g_pend_bits[e->word0 + word] |= bits;
    }
    o2n_spin_unlock(&g_hidden_lock);
}

/* Swaps the size bytes at mem, but for pages without memory; how many were
   swapped. Pages that did not change stay pending in entry id, if that is not
   0; *left: how many. */
static uint64_t hidden_swap(uint8_t *mem, uint64_t size, uint32_t id, uint32_t *left)
{
    uint64_t swapped = 0, bits = 0; /* of the word the page is in */
    uint32_t page = 0;
    *left = 0;
    for (uint64_t at = 0, len; at < size; at += len, page++) {
        len = page_rest(mem + at, size - at);
        const bool mapped = page_mapped(mem + at);
        const bool changed = mapped && swap_through(mem + at, len);
        swapped += mapped ? len : 0;
        if (id && !changed) {
            bits |= 1ull << (page % 64);
            ++*left;
        }
        const bool word_ends = page % 64 == 63 || at + len >= size;
        if (word_ends && bits) {
            pend_mark(id, page / 64, bits);
            bits = 0;
        }
    }
    return swapped;
}

/* nocpu_convert is through with entry id, and left pages are pending: the
   sweep may look at it from now on. The id, 0 if the entry is not needed. */
static uint32_t pend_finish(uint32_t id, uint32_t left)
{
    o2n_spin_lock(&g_hidden_lock);
    PendTex *const e = pend_find(id);
    if (e && !left) {
        pend_remove((uint32_t)(e - g_pend));
        id = 0;
    } else if (e) {
        e->left = left;
        e->ready = true;
        __atomic_store_n(&g_pend_any, 1, __ATOMIC_RELAXED);
        COUNT(g_pend_stat.made, 1);
    }
    o2n_spin_unlock(&g_hidden_lock);
    return id;
}

/* The size bytes of t from off of its pool on were converted, and lie at mem:
   counts and logs that. swapped: of them had memory; blank: the first page had
   no data yet. */
static void nocpu_note(const NvnTex *t, uint64_t off, const uint8_t *mem, uint64_t size,
                       uint64_t swapped, bool blank)
{
    const uint64_t lost = o2n_nvn_lost_zero(mem, size);
    if (lost) {
        LOG_SOME(64, O2N_ERR,
                 "NVN: a texture (format 0x%x, %dx%d, pool %u + 0x%lx, 0x%lx bytes) finds zeros "
                 "in %lu KiB of it: the data was an earlier pool's, and a reclaim took it",
                 t->format, t->width, t->height, t->pool->slot, (unsigned long)off,
                 (unsigned long)size, (unsigned long)(lost >> 10));
    }
    const uint64_t number = COUNT(g_hidden_tex, 1), total = COUNT(g_hidden_bytes, swapped);
    const uint64_t blanks = COUNT(g_hidden_zero, blank);
    if (log_due(number, TILED_LINES)) {
        O2N_INFO("NVN: texture %lu that brings Switch 2 tiled data in a pool the CPU cannot "
                 "access (format 0x%x, %dx%d, pool %u + 0x%lx, 0x%lx bytes%s) was converted at its "
                 "init (%lu MiB in all; %lu on memory converted before, %lu with nothing in the "
                 "first page)",
                 (unsigned long)number, t->format, t->width, t->height, t->pool->slot,
                 (unsigned long)off, (unsigned long)size,
                 blank ? ", first page 0: data not there yet?" : "", (unsigned long)(total >> 20),
                 (unsigned long)COUNTED(g_hidden_again), (unsigned long)blanks);
    }
}

/* nvnTextureInitialize: converts the size bytes of storage of t, but for the
   first skip, which are levels left out (tex_cut). The id of its pending
   pages for nocpu_pend_bind, 0 if it has none. */
static uint32_t nocpu_convert(const NvnTex *t, uint64_t skip, uint64_t size)
{
    const NvnPoolHost *const h = pool_host(t->pool);
    size &= ~127ull;
    if (!hidden_wanted(t, h, skip, size)) {
        return 0;
    }
    const uint64_t from = (uint64_t)t->off + skip, to = (uint64_t)t->off + size;
    uint32_t id, left;
    if (!hidden_claim(t, h->serial, from, to, &id)) {
        return 0;
    }
    uint8_t *const mem = t->pool->mem + from;
    const bool blank = !page_mapped(mem) || all_zero(mem, page_rest(mem, to - from));
    const uint64_t swapped = hidden_swap(mem, to - from, id, &left);
    id = id ? pend_finish(id, left) : 0;
    nocpu_note(t, from, mem, to - from, swapped, blank);
    return id;
}

/* The GPU or the runtime writes t as a texture, and tiles it itself (copies,
   clears, resolves, WriteTexels). */
static void tex_gpu_written(const NvnTex *t, const char *how)
{
    tiled_drop(t, true);
    nocpu_pend_tex_gone(t, true);
    const WatchEvent ev = {.by = WATCH_OF_TEX, .id = t ? t->slot : 0};
    WatchTex *w = t && asset_tex(t) ? watch_next(NULL, &ev, WATCH_TEX_WRITE) : NULL;
    for (; w; w = watch_next(w, &ev, WATCH_TEX_WRITE)) {
        if (watch_logged(w)) {
            O2N_INFO("NVN: watched texture %u: %s writes to it", t->slot, how);
        }
    }
}

/* Status thread: how the late data went, when there is news. */
static void pend_summary(bool final)
{
    static uint64_t told; /* the counters' sum at the last line: they only grow */
    __typeof__(g_pend_stat) s;
    s.made = COUNTED(g_pend_stat.made);
    s.late = COUNTED(g_pend_stat.late);
    s.late_bytes = COUNTED(g_pend_stat.late_bytes);
    s.gave_up = COUNTED(g_pend_stat.gave_up);
    s.gave_up_pages = COUNTED(g_pend_stat.gave_up_pages);
    s.stopped = COUNTED(g_pend_stat.stopped);
    s.full = COUNTED(g_pend_stat.full);
    const uint64_t sum = s.made + s.late + s.late_bytes + s.gave_up + s.stopped + s.full;
    const bool any = s.made || s.full, news = sum != told;
    if (!any || !(news || final)) {
        return;
    }
    told = sum;
    o2n_spin_lock(&g_hidden_lock);
    const uint32_t open = g_pend_n;
    o2n_spin_unlock(&g_hidden_lock);
    O2N_INFO("NVN: Switch 2 tiled textures where the init's exchange left pages as they were "
             "(their data may come later): %lu; it came in %lu (%lu KiB converted), not within %u "
             "submits in %lu (%lu pages); given up for a GPU write or a finalize %lu, open %u%s",
             (unsigned long)s.made, (unsigned long)s.late, (unsigned long)(s.late_bytes >> 10),
             PEND_PROBES, (unsigned long)s.gave_up, (unsigned long)s.gave_up_pages,
             (unsigned long)s.stopped, open, s.full ? "; the table was full for some" : "");
}

/* Status thread: what o2n_nvn_nocpu_pool_gone put back, when it did. */
static void back_summary(bool final)
{
    static uint64_t seen;
    o2n_spin_lock(&g_hidden_lock);
    uint64_t bytes = g_hidden_back_bytes;
    uint32_t pools = g_hidden_back_pools;
    o2n_spin_unlock(&g_hidden_lock);
    const bool news = bytes != seen;
    if (bytes && (final || news)) {
        O2N_INFO("NVN: finalized CPU-inaccessible pools had their textures' memory put into the "
                 "Switch 2's order again: %lu KiB, %u pools",
                 (unsigned long)(bytes >> 10), pools);
    }
    seen = bytes;
}

/* Whether the status thread may read game memory that could fault. Such a read
   goes into the exception entry, one thread at a time. A game thread in there
   that waits for memory waits for this thread to find some, and this thread
   would wait for it. So not when one has waited since the last call, or when
   little is free. *waits: how many have waited, ever. */
static bool memory_calm(uint64_t *waits)
{
    static uint64_t seen;
    *waits = __atomic_load_n(&g_o2n_commit.oom_waits, __ATOMIC_ACQUIRE);
    const bool waited = *waits != seen;
    seen = *waits;
    u64 used = 0, total = 0;
    svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
    return !waited && used + O2N_RPACE_LOW <= total;
}

/* Status thread: checks the watched textures and writes the summaries of
   these three sections. copy reads memory that may fault (NULL: there is no
   safe way, so none is read). final: at the stop. */
void o2n_nvn_pkg_status(bool final, int (*copy)(void *dst, const void *src, size_t n))
{
    static uint32_t events_seen = UINT32_MAX;
    const O2nCommit *c = &g_o2n_commit;
    const uint32_t tick = COUNT(g_watch_ticks, 1), count = watch_count();
    uint64_t waits;
    const bool calm = memory_calm(&waits);
    /* What is skipped has its turn at the next status; at the stop there is
       none, so only a thread that waits right now ends the checks. */
    uint32_t left = copy && (calm || final) ? count : 0;
    for (uint32_t i = 0; left && !__atomic_load_n(&c->oom_want, __ATOMIC_ACQUIRE) &&
                         __atomic_load_n(&c->oom_waits, __ATOMIC_ACQUIRE) == waits;
         i++, left--) {
        WatchTex *w = watch_at(i);
        if (w && w->cpu && watch_pool_alive(w) && watch_readable(w)) {
            watch_check(w, i, final ? "at the stop" : "status check", tick, copy);
        }
    }

    const uint32_t events = COUNTED(g_watch_events);
    if (count && (final || events != events_seen)) {
        events_seen = events;
        watch_summary(final ? "at the stop" : "status");
    }
    tiled_summary(final);
    pend_summary(final);
    back_summary(final);
}

/* --- small builders ---------------------------------------------------------------- */

/* A function of the game's API that only stores one value in an object. The
   conversion to the field's type is part of it (int to unsigned, size_t to
   32 bits). */
#define SETTER(name, Object, Arg, field)                                                           \
    static void name(Object *o, Arg v)                                                             \
    {                                                                                              \
        o->field = v;                                                                              \
    }
/* One that only reads a value. */
#define GETTER(name, Object, Ret, value)                                                           \
    static Ret name(const Object *o)                                                               \
    {                                                                                              \
        return value;                                                                              \
    }
/* Zeroes a builder but for its device: games set that before the defaults. */
#define BUILDER_RESET(b)                                                                           \
    do {                                                                                           \
        void *dev_ = (b)->dev;                                                                     \
        o2n_memset((b), 0, sizeof(*(b)));                                                          \
        (b)->dev = dev_;                                                                           \
    } while (0)

/* --- device -------------------------------------------------------------------------- */

static void nvnDeviceBuilderSetDefaults(NvnDevBuilder *b)
{
    FIRST("nvnDeviceBuilderSetDefaults");
    b->flags = 0;
}
SETTER(nvnDeviceBuilderSetFlags, NvnDevBuilder, int, flags)

/* The time source the recorder (o2n/nvn_cmd.h) measures the game's memory
   callbacks with. */
static uint64_t cb_clock(void)
{
    return armGetSystemTick();
}

static bool nvnDeviceInitialize(NvnDev *dev, const NvnDevBuilder *b)
{
    FIRST("nvnDeviceInitialize");
    g_o2n_nvn_cb_clock = cb_clock;
    *dev = (NvnDev){.flags = b->flags, .magic = NVN_DEV_MAGIC};
    g_nvn.depth = dev->depth = NVN_DEPTH_NEAR_IS_MINUS_W;
    g_nvn.origin = dev->origin = NVN_ORIGIN_LOWER_LEFT;
    O2N_INFO("NVN: device flags 0x%x; deko3d's own device comes with the first call that needs "
             "it",
             b->flags);
    return true;
}

static void nvnDeviceFinalize(NvnDev *dev)
{
    FIRST("nvnDeviceFinalize");
    dev->magic = 0; /* the deko3d device stays for the next one */
}

static void nvnDeviceGetInteger(const NvnDev *dev, int what, int *out)
{
    (void)dev;
    int32_t v = 0;
    if (o2n_nvn_device_info((uint32_t)what, &v)) {
        O2N_DEBUG("NVN: nvnDeviceGetInteger 0x%x -> %d", what, v);
    } else {
        O2N_ERR("NVN: the game asks nvnDeviceGetInteger for item 0x%x, which the runtime does not "
                "know; it gets 0", what);
        v = 0;
    }
    if (out) {
        *out = v;
    }
}

/* deko3d takes the origin and depth modes when its device is made. Whether
   *mode, what it gets, may still become m. */
static bool device_mode(uint32_t *mode, uint32_t m)
{
    if (*mode != m && __atomic_load_n(&g_nvn.device_up, __ATOMIC_ACQUIRE)) {
        return false;
    }
    *mode = m;
    return true;
}

static void nvnDeviceSetWindowOriginMode(NvnDev *dev, int mode)
{
    FIRST("nvnDeviceSetWindowOriginMode");
    dev->origin = (uint32_t)mode;
    if (!device_mode(&g_nvn.origin, dev->origin)) {
        ONCE("NVN: the game sets window origin mode %d, but the deko3d device exists already; "
             "the mode it was made with stays",
             mode);
    }
}

static void nvnDeviceSetDepthMode(NvnDev *dev, int mode)
{
    FIRST("nvnDeviceSetDepthMode");
    dev->depth = (uint32_t)mode;
    if (!device_mode(&g_nvn.depth, dev->depth)) {
        ONCE("NVN: the game sets depth mode %d, but the deko3d device exists already; the mode it "
             "was made with stays",
             mode);
    }
}

static uint64_t nvnDeviceGetTextureHandle(const NvnDev *d, int tex, int samp)
{
    (void)d;
    return (uint32_t)tex | (uint64_t)(uint32_t)samp << 20;
}

static uint64_t nvnDeviceGetImageHandle(const NvnDev *d, int id)
{
    (void)d;
    return (uint32_t)id;
}

static void nvnDeviceFinalizeCommandHandle(NvnDev *d, uint64_t h)
{
    (void)d;
    (void)h;
    /* A submit has copied or replayed the list by the time it returns, so
       there is nothing a handle still holds. */
    NOTE_ONCE("NVN: FinalizeCommandHandle does nothing here, since no list is kept after its "
              "submit");
}

/* --- frame trace, as seen from here (see "frame trace" below) ------------------------- */

enum {
    FT_GATE,       /* a: 1 the frame is shown; b: the gate's frame number */
    FT_FENCE,      /* a: sync slot; b: 1 queued in a shown frame of the gate's thread */
    FT_WAIT,       /* a: sync slot; b: bit 0 gpu_sync_ahead may answer it, bit 1 the sync's
                      last fence came from a shown frame, bits 8..15 its fences queued and
                      not run, bits 16.. the timeout in ms */
    FT_WAITED,     /* a: NVN_SYNC_* result; b: microseconds waited */
    FT_QWAIT,      /* a: sync slot */
    FT_SUBMIT,     /* a: lists; b: NVN_SUBMIT_* flags */
    FT_ACQUIRE,    /* a: sync slot */
    FT_PRESENT,
    FT_FINISH,
    FT_STEPS,      /* a: the steps frame_steps gave; b: microseconds since the last such frame */
    /* From the service thread (NVN_FT_SV_*): */
    FT_SV_ACQUIRE, /* a: microseconds its image acquire waited; b: the image */
    FT_SV_REPLAY,  /* a: lists; b: microseconds the replay of a submit took */
    FT_SV_CPU,     /* the same replay: a: CPU time; b: ring waits */
    FT_SV_GPU,     /* a: hand-offs to the GPU; b: GPU blocks made (NVN_FT_NUS) */
    FT_SV_LOAD,    /* a: shader loads (NVN_FT_NUS); b: their shader pack reads */
    FT_SV_FRAME,   /* a frame's timestamps read: a: its GPU busy time; b: time since its present */
    FT_KINDS,
};
/* Too many to log one by one: only counted between the others. */
enum { FT_REC_BEGIN, FT_REC_END, FT_FLUSH, FT_COUNTED };
static void ft_ev(uint32_t kind, uint32_t a, uint32_t b);
static void ft_count(uint32_t kind);
static void ft_gate(bool show, bool steps);

static uint32_t pgate_frame(void);
static uint64_t pgate_submit_flags(void);

/* --- queues ---------------------------------------------------------------------------- */

static void nvnQueueBuilderSetDefaults(NvnQueueBuilder *b)
{
    FIRST("nvnQueueBuilderSetDefaults");
    BUILDER_RESET(b);
}
SETTER(nvnQueueBuilderSetDevice, NvnQueueBuilder, void *, dev)
SETTER(nvnQueueBuilderSetFlags, NvnQueueBuilder, int, flags)
SETTER(nvnQueueBuilderSetCommandMemorySize, NvnQueueBuilder, size_t, cmd_size)
SETTER(nvnQueueBuilderSetComputeMemorySize, NvnQueueBuilder, size_t, comp_size)
SETTER(nvnQueueBuilderSetControlMemorySize, NvnQueueBuilder, size_t, ctl_size)
SETTER(nvnQueueBuilderSetCommandFlushThreshold, NvnQueueBuilder, size_t, flush)
SETTER(nvnQueueBuilderSetPrimaryQueue, NvnQueueBuilder, void *, primary)

static bool nvnQueueInitialize(NvnQueue *q, const NvnQueueBuilder *b)
{
    FIRST("nvnQueueInitialize");
    *q = (NvnQueue){0};
    ensure_device();
    NvnQueueHost *hosts = g_nvn.queues;
    uint32_t slot = take_slot(&hosts->used, sizeof(*hosts), NVN_MAX_QUEUES);
    if (!slot) {
        O2N_ERR("NVN: the game makes more than %u queues", NVN_MAX_QUEUES);
        return false;
    }
    NvnCall up = {.op = NC_QUEUE_INIT, .a = {slot, b->flags}};
    if (rpc(&up) != 0) {
        hosts[slot - 1].used = 0; /* the service thread has logged why */
        return false;
    }
    O2N_INFO("NVN: queue %u up (flags 0x%x; memory for commands 0x%x, control 0x%x, compute "
             "0x%x)",
             slot, b->flags, b->cmd_size, b->ctl_size, b->comp_size);
    q->dev = b->dev;
    q->slot = slot;
    q->magic = NVN_QUEUE_MAGIC;
    return true;
}

/* The queue's slot, 0 if q is not a queue. */
static uint32_t queue_slot(const NvnQueue *q)
{
    return q && q->magic == NVN_QUEUE_MAGIC && q->slot <= NVN_MAX_QUEUES ? q->slot : 0;
}

static void nvnQueueFinalize(NvnQueue *q)
{
    FIRST("nvnQueueFinalize");
    uint32_t slot = queue_slot(q);
    if (slot) {
        NvnCall c = {.op = NC_QUEUE_FINI, .a = {slot}};
        rpc(&c);
        q->magic = 0;
    }
}

/* Queues c, or makes it at once if it cannot be queued. */
static void post_or_run(NvnCall *c, const uint64_t *h, uint32_t n, uint32_t kind)
{
    if (!post(c, h, n, kind)) {
        rpc(c);
    }
}

static bool g_defer_used; /* the game ever recorded a deferred bind or push */
static void defer_snapshot(uint64_t handle);

/* The first word of the list a handle leads to, if the runtime did not make
   that list; 0 if it did, or if there is nothing to read. */
static uint64_t foreign_word(uint64_t handle)
{
    if (!handle || (handle & 7)) {
        return 0;
    }
    const uint64_t word = *(const uint64_t *)(uintptr_t)handle;
    switch (word >> 62) {
    case O2N_NVN_CTL_PIECE:
    case O2N_NVN_CTL_LINK:
        return 0;
    default:
        return word;
    }
}

/* Names the caller of submits with handles that are not ours, in four log
   lines at most: the replay drops such a list as "list broken". */
static void submit_check(const NvnQueue *q, int n, const uint64_t *h, const void *caller)
{
    enum { MOST = 4 };
    static uint32_t lines;
    if (__atomic_load_n(&lines, __ATOMIC_RELAXED) >= MOST) {
        return;
    }
    for (int i = 0; i < n; i++) {
        const uint64_t word = foreign_word(h[i]);
        if (!word) {
            continue;
        }
        if (__atomic_fetch_add(&lines, 1, __ATOMIC_RELAXED) >= MOST) {
            return;
        }
        O2N_ERR("NVN: nvnQueueSubmitCommands(queue %u): handle %d of %d, 0x%lx, leads to word "
                "0x%lx, and the runtime made no such list; caller 0x%lx",
                q->slot, i, n, (unsigned long)h[i], (unsigned long)word,
                (unsigned long)(uintptr_t)caller);
    }
}

static void nvnQueueSubmitCommands(NvnQueue *q, int n, const uint64_t *h)
{
    FIRST("nvnQueueSubmitCommands");
    uint32_t slot = queue_slot(q);
    if (!slot || n <= 0 || !h) {
        return;
    }
    q->submits++;
    submit_check(q, n, h, __builtin_return_address(0));
    /* Commands recorded with a value to be read at the submit: read it now. */
    const bool deferred = __atomic_load_n(&g_defer_used, __ATOMIC_RELAXED);
    for (int i = 0; deferred && i < n; i++) {
        defer_snapshot(h[i]);
    }
    uint64_t flags = pgate_submit_flags();
    ft_ev(FT_SUBMIT, (uint32_t)n, (uint32_t)flags);
    NvnCall c = {.op = NC_SUBMIT, .a = {slot, (uint64_t)n, flags}, .p = {h}};
    post_or_run(&c, h, (uint32_t)n, 0);
}

static void nvnQueueFlush(NvnQueue *q)
{
    (void)q; /* each submit reaches the GPU without it */
}

/* Returns when the GPU has run everything the queue got. */
static void nvnQueueFinish(NvnQueue *q)
{
    FIRST("nvnQueueFinish");
    uint32_t slot = queue_slot(q);
    if (!slot) {
        return;
    }
    ft_ev(FT_FINISH, 0, 0);
    /* The first call queues a fence, the next ones wait for it a slice each
       (result 1: not yet), so other threads get the mailbox in between. */
    NvnCall c = {.op = NC_QUEUE_FINISH, .a = {slot, 0}};
    while (rpc(&c) == 1) {
        c = (NvnCall){.op = NC_QUEUE_FINISH, .a = {slot, 1}};
    }
}

static uint32_t sync_slot(const NvnSync *s)
{
    return s && s->magic == NVN_SYNC_MAGIC && s->slot <= NVN_MAX_SYNCS ? s->slot : 0;
}

/* NvnSyncHost.state 3 (gpu_present_wait = game): the sync stands for a window
   texture, to be free once present present_at has run; then it is 2. This
   leaves state 3 for `to` unless something else already did. */
static void sync_leave_present(NvnSyncHost *h, uint32_t to)
{
    uint32_t present = 3;
    __atomic_compare_exchange_n(&h->state, &present, to, false, __ATOMIC_ACQ_REL,
                                __ATOMIC_RELAXED);
}

/* The sync gets a fence, on a queue or in a command buffer: from now on a
   wait is for that, as on a sync never fenced before. */
static void sync_fenced(uint32_t slot)
{
    if (slot) {
        sync_leave_present(&g_nvn.syncs[slot - 1], 0);
    }
}

/* Records the calling thread in *tls, and its id in *tid when it is another
   thread than last time. */
static void note_thread(uint64_t *tls, uint64_t *tid)
{
    uint64_t me = tls_self();
    if (__atomic_exchange_n(tls, me, __ATOMIC_RELAXED) != me) {
        uint64_t id = 0;
        svcGetThreadId(&id, CUR_THREAD_HANDLE);
        __atomic_store_n(tid, id, __ATOMIC_RELAXED);
    }
}

/* The class of a wait in NvnFeedStat's bins: up to 1, 3, 6, 10, 20 ms, more. */
static uint32_t wait_bin(uint64_t ticks)
{
    uint64_t ms = armTicksToNs(ticks) / 1000000u;
    return ms < 6 ? (ms >= 1) + (ms >= 3) : 3 + (ms >= 10) + (ms >= 20);
}

/* The followed sync is fenced (NvnFeedStat): by which thread, and how long
   after the last wait for it ended. */
static void feed_fenced(void)
{
    note_thread(&g_o2n_feed_tls, &g_nvn_feed.fence.tid);
    uint64_t since = __atomic_exchange_n(&g_feed_ret, 0, __ATOMIC_ACQ_REL);
    if (since) {
        uint64_t gap = armGetSystemTick() - since;
        __atomic_add_fetch(&g_nvn_feed.fence.n, 1, __ATOMIC_RELAXED);
        __atomic_add_fetch(&g_nvn_feed.fence.gap_ticks, gap, __ATOMIC_RELAXED);
        __atomic_add_fetch(&g_nvn_feed.fence.gap_bins[wait_bin(gap)], 1, __ATOMIC_RELAXED);
    }
}

static void nvnQueueFenceSync(NvnQueue *q, NvnSync *s, int cond, int flags)
{
    (void)cond;
    (void)flags;
    uint32_t queue = queue_slot(q), slot = sync_slot(s);
    if (!queue || !slot) {
        return;
    }
    sync_fenced(slot);
    if (slot == __atomic_load_n(&g_feed_slot, __ATOMIC_RELAXED)) {
        feed_fenced();
    }
    /* gpu_sync_ahead (nvn_dk.c sync_poll) asks whether a frame that the
       present gate shows queued the fence. */
    uint32_t shown = pgate_frame() == 1;
    __atomic_store_n(&g_nvn.syncs[slot - 1].ahead, shown, __ATOMIC_RELEASE);
    ft_ev(FT_FENCE, slot, shown);
    NvnCall c = {.op = NC_QUEUE_FENCE, .a = {queue, slot}};
    post_or_run(&c, NULL, 0, 1);
}

static bool nvnQueueWaitSync(NvnQueue *q, const NvnSync *s)
{
    uint32_t queue = queue_slot(q), slot = sync_slot(s);
    if (!queue || !slot) {
        return false;
    }
    ft_ev(FT_QWAIT, slot, 0);
    NvnCall c = {.op = NC_QUEUE_WAIT, .a = {queue, slot}};
    post_or_run(&c, NULL, 0, 2);
    return true;
}

/* --- syncs ------------------------------------------------------------------------------- */

/* A sync slot starts anew: nothing of the sync that had it before is left but
   the counts posted and done, which go on. The write to cmd_fenced comes
   last, for a wait that looks at it first (sync_wait_here). */
static void sync_reset(NvnSyncHost *h)
{
    h->state = 0;
    h->present_at = 0;
    o2n_memset(&h->fence, 0, sizeof(h->fence));
    __atomic_store_n(&h->last.sem, NULL, __ATOMIC_RELAXED);
    __atomic_store_n(&h->before.sem, NULL, __ATOMIC_RELAXED);
    __atomic_store_n(&h->cmd_fenced, 0u, __ATOMIC_RELEASE);
}

static bool nvnSyncInitialize(NvnSync *s, void *d)
{
    (void)d;
    FIRST("nvnSyncInitialize");
    NvnSyncHost *hosts = g_nvn.syncs;
    const uint32_t slot = take_slot(&hosts->used, sizeof(*hosts), NVN_MAX_SYNCS);
    if (slot) {
        sync_reset(&hosts[slot - 1]);
        *s = (NvnSync){.magic = NVN_SYNC_MAGIC, .slot = slot};
    } else {
        ONCE("NVN: the game has made all %u syncs there can be", NVN_MAX_SYNCS);
    }
    return slot != 0;
}

static void clear_if(uint32_t *slot, uint32_t was)
{
    __atomic_compare_exchange_n(slot, &was, 0u, false, __ATOMIC_RELAXED, __ATOMIC_RELAXED);
}

static void nvnSyncFinalize(NvnSync *s)
{
    uint32_t slot = sync_slot(s);
    if (slot) {
        clear_if(&g_nvn_fa.slot, slot);
        clear_if(&g_feed_slot, slot);
        /* Queued fences and waits may name the slot: the service thread
           frees it after them, so no new sync gets it before. */
        NvnCall c = {.op = NC_SYNC_FINI, .a = {slot}};
        if (!post(&c, NULL, 0, 4)) {
            __atomic_store_n(&g_nvn.syncs[slot - 1].used, 0, __ATOMIC_RELEASE);
        }
    }
    s->magic = 0;
}

/* Sleeps until *word is no longer `seen`, at most `left` ns and 100 ms: the
   waker may miss a waiter that is on its way. */
static void wait_word(uint32_t *word, uint32_t seen, uint64_t left)
{
    svcWaitForAddress(word, ArbitrationType_WaitIfEqual, (s32)seen,
                      (s64)(left < 100000000ull ? left : 100000000ull));
}

/* One look at such a sync: the answer for the game, or PRESENT_TO_COME.
   *run: how many presents had run. */
enum { PRESENT_TO_COME = -2 };
static int present_sync_look(NvnSyncHost *h, uint32_t at, bool slept, uint32_t *run)
{
    *run = __atomic_load_n(&g_nvn_post.presents_run, __ATOMIC_ACQUIRE);
    if ((int32_t)(*run - at) >= 0) {
        sync_leave_present(h, 2);
        return slept ? NVN_SYNC_CONDITION_SATISFIED : NVN_SYNC_ALREADY_SIGNALED;
    }
    if (__atomic_load_n(&h->state, __ATOMIC_ACQUIRE) != 3) {
        return -1;
    }
    return o2n_gfx_stuck() ? NVN_SYNC_FAILED : PRESENT_TO_COME;
}

/* A wait of the game with an end to it. */
typedef struct {
    uint64_t began, limit; /* ticks; ns */
} TimedWait;

static TimedWait wait_begin(uint64_t limit)
{
    return (TimedWait){.began = armGetSystemTick(), .limit = limit};
}

/* The ns it may still take, 0 if its time is up. */
static uint64_t wait_left(const TimedWait *w)
{
    const uint64_t spent = armTicksToNs(armGetSystemTick() - w->began);
    return spent < w->limit ? w->limit - spent : 0;
}

/* nvnSyncWait for a window texture (state 3): until present present_at has
   run. Here in the game's thread, as the console's driver waits for the
   display, so that the mailbox is free for other threads. -1: the sync was
   fenced meanwhile, and the wait is for that fence. */
static int present_sync_wait(NvnSyncHost *h, uint64_t timeout)
{
    const uint32_t at = __atomic_load_n(&h->present_at, __ATOMIC_RELAXED);
    const TimedWait w = wait_begin(timeout);
    uint32_t run;
    int result = present_sync_look(h, at, false, &run);
    if (result != PRESENT_TO_COME) {
        return result;
    }
    uint64_t left = wait_left(&w);
    if (!left) {
        return NVN_SYNC_TIMEOUT_EXPIRED;
    }
    do {
        o2n_gfx_kick();
        wait_word(&g_nvn_post.presents_run, run, left);
        result = present_sync_look(h, at, true, &run);
        if (result == PRESENT_TO_COME && !(left = wait_left(&w))) {
            result = NVN_SYNC_TIMEOUT_EXPIRED;
        }
    } while (result == PRESENT_TO_COME);
    const uint64_t took = armGetSystemTick() - w.began;
    __atomic_fetch_add(&g_nvn_waited.ticks[0], took, __ATOMIC_RELAXED);
    __atomic_fetch_add(&g_nvn_waited.window_ticks, took, __ATOMIC_RELAXED);
    __atomic_fetch_add(&g_nvn_waited.windows, 1, __ATOMIC_RELAXED);
    return result;
}

/* A GPU semaphore and the value it has once a fence has passed. */
typedef struct {
    volatile uint32_t *word;
    uint32_t value;
} GpuFence;

static bool gpu_passed(GpuFence f)
{
    return (int32_t)(*f.word - f.value) >= 0;
}

/* What the service thread published about a sync's last two fences. It
   writes under the sequence count point_seq (odd meanwhile). */
typedef struct {
    GpuFence last, prev;
    /* prev is older work on the same queue, and the queue has no newer fence
       of another sync than last. */
    bool in_row;
} SyncFences;

static GpuFence fence_seen(volatile uint32_t *const *word, const uint32_t *value)
{
    GpuFence f;
    f.word = __atomic_load_n(word, __ATOMIC_RELAXED);
    f.value = __atomic_load_n(value, __ATOMIC_RELAXED);
    return f;
}

/* One try at reading them. False if the service thread wrote meanwhile; then
   *f may be a mix of two states. */
static bool sync_fences_try(const NvnSyncHost *h, SyncFences *f)
{
    const uint32_t before = __atomic_load_n(&h->point_seq, __ATOMIC_ACQUIRE);
    if (before & 1u) {
        return false;
    }
    f->last = fence_seen(&h->last.sem, &h->last.value);
    f->prev = fence_seen(&h->before.sem, &h->before.value);
    const uint32_t number = __atomic_load_n(&h->last_number, __ATOMIC_RELAXED);
    const uint32_t last_on = __atomic_load_n(&h->last.queue, __ATOMIC_RELAXED);
    const uint32_t prev_on = __atomic_load_n(&h->before.queue, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_ACQUIRE); /* the values above, then the count again */
    if (__atomic_load_n(&h->point_seq, __ATOMIC_RELAXED) != before) {
        return false;
    }
    f->in_row = last_on < NVN_MAX_QUEUES && prev_on == last_on &&
                number == __atomic_load_n(&g_nvn_sync_pub[last_on], __ATOMIC_ACQUIRE);
    return true;
}

/* False if they kept changing; then nothing is known. */
static bool sync_fences(const NvnSyncHost *h, SyncFences *f)
{
    uint32_t tries = 8;
    while (!sync_fences_try(h, f)) {
        if (--tries == 0) {
            return false;
        }
    }
    return true;
}

/* A thread that waits for the GPU first spins, then looks at this interval. */
#define SYNC_SPIN_NS 20000ull
#define SYNC_LOOK_NS 100000ull

/* The game has the GPU's answer: the service thread first converts the
   timestamps it may read now, as it does for NC_SYNC_POLL
   (o2n_nvn_ts_serve). */
static void timestamps_wait(void)
{
    if (o2n_nvn_ts_mode() != O2N_TS_NS) {
        return;
    }
    uint32_t want = __atomic_add_fetch(&g_nvn_ts.want, 1u, __ATOMIC_ACQ_REL);
    o2n_gfx_kick();
    uint32_t done = __atomic_load_n(&g_nvn_ts.done, __ATOMIC_ACQUIRE);
    while ((int32_t)(done - want) < 0 && !o2n_gfx_stuck()) {
        wait_word(&g_nvn_ts.done, done, UINT64_MAX);
        done = __atomic_load_n(&g_nvn_ts.done, __ATOMIC_ACQUIRE);
    }
}

/* gpu_frame_ahead answered the wait on sync slot before its fence f passed.
   Service calls that could touch that work wait for f first (nvn_dk.c
   frame_ahead_settle). The game reads that frame's timestamps a frame
   later. */
static void frame_ahead_answered(uint32_t slot, GpuFence f)
{
    uint32_t seq = __atomic_load_n(&g_nvn_fa.seq, __ATOMIC_RELAXED);
    __atomic_store_n(&g_nvn_fa.seq, seq + 1u, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    __atomic_store_n(&g_nvn_fa.sem, f.word, __ATOMIC_RELAXED);
    __atomic_store_n(&g_nvn_fa.value, f.value, __ATOMIC_RELAXED);
    __atomic_store_n(&g_nvn_fa.seq, seq + 2u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_nvn_fa.pending, slot, __ATOMIC_RELEASE);
    __atomic_add_fetch(&g_nvn_fa.answers, 1, __ATOMIC_RELAXED);
    o2n_gfx_kick();
}

/* What the game's own thread sees of a sync it waits for. */
typedef enum {
    FENCE_ELSEWHERE, /* a fence in a command buffer, none yet, a window texture */
    FENCE_QUEUED,    /* the service thread has yet to run it */
    FENCE_WITH_GPU,
    FENCE_PASSED,
    FENCE_NEXT /* with the GPU, and gpu_frame_ahead need not wait for it */
} FenceSeen;

/* One such wait. */
typedef struct {
    NvnSyncHost *h;
    /* gpu_frame_ahead: this is the frame sync's wait on the thread that takes
       the window textures. It ends once the fence is with the GPU and the one
       before it (the last frame's) has passed: the game then builds its next
       frame while the GPU draws this one, but is never more than one ahead. */
    bool may_lead;
    bool counted;  /* for the log: why it could not end sooner */
    uint32_t done; /* how many of the sync's queued fences had run */
    SyncFences f;
} FenceWait;

static FenceSeen fence_look(FenceWait *w)
{
    if (__atomic_load_n(&w->h->cmd_fenced, __ATOMIC_ACQUIRE)) {
        return FENCE_ELSEWHERE;
    }
    w->done = __atomic_load_n(&w->h->done, __ATOMIC_ACQUIRE);
    if ((int32_t)(__atomic_load_n(&w->h->posted, __ATOMIC_ACQUIRE) - w->done) > 0) {
        return FENCE_QUEUED;
    }
    if (__atomic_load_n(&w->h->state, __ATOMIC_ACQUIRE) != 1 || !sync_fences(w->h, &w->f) ||
        !w->f.last.word) {
        return FENCE_ELSEWHERE;
    }
    if (gpu_passed(w->f.last)) {
        return FENCE_PASSED;
    }
    if (!w->may_lead || !w->f.prev.word) {
        return FENCE_WITH_GPU;
    }
    if (w->f.in_row && gpu_passed(w->f.prev)) {
        return FENCE_NEXT;
    }
    if (!w->counted) {
        w->counted = true;
        __atomic_add_fetch(w->f.in_row ? &g_nvn_fa.prev_waits : &g_nvn_fa.later, 1,
                           __ATOMIC_RELAXED);
    }
    return FENCE_WITH_GPU;
}

/* nvnSyncWait for a fence queued on a queue, in the game's own thread, as in
   the console's driver: a wait in the service thread would keep the mailbox,
   and with it the replay and every other thread's calls. First the fence has
   to be run by the service thread, which wakes us then; after that its
   GPU semaphore is looked at, one priority step up (o2n_gfx_boost).
   *waited: this thread had to wait. -1: not a sync for this, ask the service
   thread. */
static int sync_wait_here(uint32_t slot, uint64_t timeout, bool *waited)
{
    FenceWait w = {.h = &g_nvn.syncs[slot - 1]};
    w.may_lead = __atomic_load_n(&g_nvn_fa.on, __ATOMIC_RELAXED) &&
                 slot == __atomic_load_n(&g_nvn_fa.slot, __ATOMIC_RELAXED) &&
                 tls_self() == __atomic_load_n(&g_nvn_feed.window.tls, __ATOMIC_RELAXED);
    const TimedWait t = wait_begin(timeout);
    int32_t boosted = -1;
    int result = -1;
    FenceSeen seen;
    while ((seen = fence_look(&w)) == FENCE_QUEUED || seen == FENCE_WITH_GPU) {
        const bool stuck = o2n_gfx_stuck();
        const uint64_t left = stuck ? 0 : wait_left(&t);
        if (!left) {
            result = stuck ? NVN_SYNC_FAILED : NVN_SYNC_TIMEOUT_EXPIRED;
            break;
        }
        *waited = true;
        if (seen == FENCE_WITH_GPU && timeout - left < SYNC_SPIN_NS) {
            __asm__ volatile("yield"); /* the GPU is often just about done */
            continue;
        }
        if (boosted < 0) {
            boosted = o2n_gfx_boost();
        }
        if (seen == FENCE_WITH_GPU) {
            svcSleepThread((s64)(left < SYNC_LOOK_NS ? left : SYNC_LOOK_NS));
        } else {
            o2n_gfx_kick();
            wait_word(&w.h->done, w.done, left);
        }
    }
    o2n_gfx_unboost(boosted);
    if (*waited) {
        __atomic_fetch_add(&g_nvn_waited.ticks[0], armGetSystemTick() - t.began, __ATOMIC_RELAXED);
    }
    if (seen == FENCE_PASSED) {
        timestamps_wait();
    } else if (seen == FENCE_NEXT) {
        frame_ahead_answered(slot, w.f.last);
    } else {
        return result;
    }
    return *waited ? NVN_SYNC_CONDITION_SATISFIED : NVN_SYNC_ALREADY_SIGNALED;
}

/* nvnSyncWait through the service thread. In slices of a few ms, so that
   other threads get the mailbox between them: one of them may have to signal
   this sync. The time is measured, since the service thread may answer a
   slice early while work is queued (o2n_nvn_serve_early). */
static int sync_wait_service(uint32_t slot, uint64_t timeout, bool ahead, bool waited)
{
    const TimedWait t = wait_begin(timeout);
    uint64_t slice = 0; /* the first call only looks */
    do {
        NvnCall c = {.op = NC_SYNC_POLL, .a = {slot, slice, ahead}};
        const uint32_t answer = rpc(&c);
        if (answer == NVN_SYNC_ALREADY_SIGNALED) {
            return waited ? NVN_SYNC_CONDITION_SATISFIED : NVN_SYNC_ALREADY_SIGNALED;
        }
        if (answer != NVN_SYNC_TIMEOUT_EXPIRED) {
            return NVN_SYNC_FAILED;
        }
        waited = true;
        slice = wait_left(&t);
        slice = slice < NVN_WAIT_SLICE_NS ? slice : NVN_WAIT_SLICE_NS;
    } while (slice);
    return NVN_SYNC_TIMEOUT_EXPIRED;
}

/* nvnSyncWait but for its notes for the log and the frame trace. */
static int sync_wait(const NvnSync *s, uint64_t timeout)
{
    const uint32_t slot = sync_slot(s);
    if (!slot) {
        return NVN_SYNC_FAILED;
    }
    NvnSyncHost *const h = &g_nvn.syncs[slot - 1];
    int result = -1;
    if (__atomic_load_n(&h->state, __ATOMIC_ACQUIRE) == 3) {
        result = present_sync_wait(h, timeout);
    }
    if (result >= 0) {
        return result;
    }
    /* gpu_sync_ahead (nvn_dk.c sync_poll): in a frame that is not shown, a
       wait for a fence of a shown frame may end before the GPU has passed
       it. The service thread decides that. */
    const bool hidden = pgate_frame() == 2;
    bool waited = false;
    if (!hidden || !__atomic_load_n(&h->ahead, __ATOMIC_ACQUIRE)) {
        const TimedWait t = wait_begin(timeout);
        result = sync_wait_here(slot, timeout, &waited);
        if (result < 0 && waited) { /* the sync changed meanwhile: go on with the time left */
            timeout = wait_left(&t);
        }
    }
    return result >= 0 ? result : sync_wait_service(slot, timeout, hidden, waited);
}

/* A wait for a window texture ended at tick `end` after `took`. */
static void feed_window_waited(uint64_t end, uint64_t took)
{
    note_thread(&g_nvn_feed.window.tls, &g_nvn_feed.window.tid);
    __atomic_add_fetch(&g_nvn_feed.window.bins[wait_bin(took)], 1, __ATOMIC_RELAXED);
    __atomic_add_fetch(&g_nvn_feed.window.ticks, took, __ATOMIC_RELAXED);
    g_win_dur = took;
    __atomic_store_n(&g_win_ret, end, __ATOMIC_RELEASE);
}

/* A fence wait ended at tick `end`. If it is the window texture thread's first
   one after its window wait: from that to this the game decides its frame rate
   (pair_bins). */
static void feed_control(uint64_t end)
{
    static const uint16_t upto[7] = {250, 300, 320, 330, 340, 400, 500}; /* 0.1 ms */
    const uint64_t window = __atomic_load_n(&g_win_ret, __ATOMIC_ACQUIRE);
    if (!window || tls_self() != __atomic_load_n(&g_nvn_feed.window.tls, __ATOMIC_RELAXED)) {
        return;
    }
    __atomic_store_n(&g_win_ret, 0, __ATOMIC_RELAXED);
    const uint64_t between = end - window, tenths = armTicksToNs(between) / 100000u;
    uint32_t bin = 7;
    while (bin && tenths < upto[bin - 1]) {
        bin--;
    }
    __atomic_add_fetch(&g_nvn_feed.pair_bins[bin], 1, __ATOMIC_RELAXED);
    g_ctl_t[g_ctl_n % 8] = between;
    g_ctl_w[g_ctl_n % 8] = g_win_dur;
    g_ctl_n++;
}

/* A wait for a fence of sync slot ended at tick `end` after `took`. */
static void feed_fence_waited(uint32_t slot, uint64_t end, uint64_t took)
{
    feed_control(end);
    __atomic_add_fetch(&g_sync_waited[slot - 1].ticks, took, __ATOMIC_RELAXED);
    if (__atomic_load_n(&g_feed_slot, __ATOMIC_RELAXED) != slot) {
        return;
    }
    note_thread(&g_nvn_feed.wait.tls, &g_nvn_feed.wait.tid);
    __atomic_store_n(&g_feed_ret, end, __ATOMIC_RELEASE);
    __atomic_add_fetch(&g_nvn_feed.wait.n, 1, __ATOMIC_RELAXED);
    __atomic_add_fetch(&g_nvn_feed.wait.ticks, took, __ATOMIC_RELAXED);
}

static int nvnSyncWait(
const NvnSync *s, uint64_t timeout)
{
    uint32_t slot = sync_slot(s), state = 0;
    const NvnSyncHost *h = slot ? &g_nvn.syncs[slot - 1] : NULL;
    if (h) {
        const uint32_t posted = __atomic_load_n(&h->posted, __ATOMIC_ACQUIRE);
        const uint32_t queued = posted - __atomic_load_n(&h->done, __ATOMIC_ACQUIRE);
        const uint64_t ms = timeout / 1000000u;
        uint32_t what = pgate_frame() == 2 ? 1u : 0u;
        what |= __atomic_load_n(&h->ahead, __ATOMIC_ACQUIRE) ? 2u : 0u;
        what |= (queued > 0xFFu ? 0xFFu : queued) << 8;
        what |= (uint32_t)(ms > 0xFFFFu ? 0xFFFFu : ms) << 16;
        ft_ev(FT_WAIT, slot, what);
        /* From before the wait, which can turn 3 into 2. */
        state = __atomic_load_n(&h->state, __ATOMIC_ACQUIRE);
    }
    uint64_t start = armGetSystemTick();
    int result = sync_wait(s, timeout);
    uint64_t end = armGetSystemTick(), took = end - start;
    if (state >= 2) {
        feed_window_waited(end, took);
    } else if (state == 1) {
        feed_fence_waited(slot, end, took);
    }
    uint64_t us = armTicksToNs(took) / 1000u;
    ft_ev(FT_WAITED, (uint32_t)result, us > UINT32_MAX ? UINT32_MAX : (uint32_t)us);
    return result;
}

/* --- memory pools --------------------------------------------------------------------------- */

static void nvnMemoryPoolBuilderSetDefaults(NvnPoolBuilder *b)
{
    FIRST("nvnMemoryPoolBuilderSetDefaults");
    BUILDER_RESET(b);
    b->flags = NVN_POOL_CPU_NO_ACCESS | NVN_POOL_GPU_CACHED; /* as both consoles' drivers */
}
SETTER(nvnMemoryPoolBuilderSetDevice, NvnPoolBuilder, void *, dev)
SETTER(nvnMemoryPoolBuilderSetFlags, NvnPoolBuilder, int, flags)

static void nvnMemoryPoolBuilderSetStorage(NvnPoolBuilder *b, void *m, size_t n)
{
    b->mem = m;
    b->size = n;
}

/* NC_POOL_BLOCK's second argument. */
enum { POOL_MAKE = 0, POOL_DESTROY = 1, POOL_GIVE_BACK = 2, POOL_PREMAP = 3 };

static void pool_block_call(uint32_t slot, uint64_t what)
{
    rpc(&(NvnCall){.op = NC_POOL_BLOCK, .a = {slot, what}});
}

/* The record of a new pool in slot. Field by field: some belong to the service
   thread, and its lists of blocks are empty already. `state` comes last. */
static void pool_host_start(NvnPoolHost *h, const NvnPoolBuilder *b, const void *maker)
{
    h->lr = (uint64_t)(uintptr_t)maker;
    h->flags = b->flags;
    h->size = b->size;
    h->cpu = b->mem;
    h->serial++;
    /* No memory block yet, no part of a virtual pool, */
    h->mb = NULL;
    h->virt.pool = NULL;
    h->gpu = h->virt.alias_off = 0;
    h->virt.alias = h->virt.pending = h->virt.told = 0;
    h->virt.largest = h->virt.asked[0] = h->virt.asked[1] = 0;
    /* no levels left out, no memory given back, nothing noted. */
    h->back.cut_lo = h->back.cut_hi = 0;
    h->back.at_start = 0;
    h->warned = h->cmdmem = false;
    __atomic_store_n(&h->state, 0, __ATOMIC_RELEASE);
}

/* Whether memory of a new pool that the game never wrote goes back to the
   system until the GPU needs it (o2n/giveback.h): large ones for render
   targets, or behind virtual pools, that the CPU may not touch. */
static bool pool_gives_back(const NvnPoolBuilder *b)
{
    const uint32_t use = b->flags & (NVN_POOL_COMPRESSIBLE | NVN_POOL_PHYSICAL);
    const uint32_t kind =
        b->flags & (NVN_POOL_CPU_NO_ACCESS | NVN_POOL_VIRTUAL | NVN_POOL_SHADER_CODE);
    return use && kind == NVN_POOL_CPU_NO_ACCESS && b->mem && b->size >= 4u << 20;
}

/* Whether the service thread maps it ahead (only with gpu_pool_premap). */
static bool pool_premaps(const NvnPoolBuilder *b)
{
    const uintptr_t at = (uintptr_t)b->mem;
    return o2n_premap_fits(b->flags, at, b->size) && !o2n_nvn_may_drop(at) &&
           o2n_nvn_premap_offer();
}

/* A pool gets its number here. Its deko3d memory block comes at the first use
   (pool_gpu) or, for some kinds, at the end of this. */
static bool nvnMemoryPoolInitialize(NvnPool *p, const NvnPoolBuilder *b)
{
    FIRST("nvnMemoryPoolInitialize");
    const uint32_t slot = take_slot(&g_nvn.pools[0].used, sizeof(g_nvn.pools[0]), NVN_MAX_POOLS);
    if (!slot) {
        *p = (NvnPool){0};
        O2N_ERR("NVN: the game has made all %u memory pools there can be", NVN_MAX_POOLS);
        return false;
    }
    raise_to(&g_nvn.pools_top, slot);
    pool_host_start(&g_nvn.pools[slot - 1], b, __builtin_return_address(0));
    *p = (NvnPool){.magic = NVN_POOL_MAGIC, .slot = slot, .mem = b->mem, .size = b->size,
                   .flags = b->flags};

    const bool is_virtual = b->flags & NVN_POOL_VIRTUAL;
    cpu_span_note(slot, is_virtual ? NULL : b->mem, b->size);
    O2N_INFO("NVN: new memory pool %u of 0x%lx bytes, storage at 0x%lx, flags 0x%x%s", slot,
             (unsigned long)b->size, (unsigned long)(uintptr_t)b->mem, b->flags,
             is_virtual ? " (virtual, with no GPU range before something uses it)" : "");
    if (!is_virtual) {
        o2n_nvn_drop_check(slot, b->flags, b->mem, b->size);
    }
    if (pool_gives_back(b)) {
        pool_block_call(slot, POOL_GIVE_BACK);
    } else if (pool_premaps(b)) {
        pool_block_call(slot, POOL_PREMAP);
    }
    return true;
}

/* Whether the service thread has anything to do for a pool that goes: GPU
   blocks, windows of virtual pools that may show its pages (any mapped run
   may), memory given back, data to be remembered or put back in the Switch
   2's order. */
static bool pool_needs_service(const NvnPoolHost *h, uint32_t slot)
{
    if (pool_whole(h) || __atomic_load_n(&h->premap, __ATOMIC_ACQUIRE) ||
        __atomic_load_n(&h->part.win, __ATOMIC_ACQUIRE)) {
        return true; /* the GPU has some of it */
    }
    if (h->virt.alias || __atomic_load_n(&g_nvn_vp_runs, __ATOMIC_RELAXED) ||
        __atomic_load_n(&h->back.at_start, __ATOMIC_ACQUIRE)) {
        return true;
    }
    return o2n_nvn_fin_drop_wanted(h->flags, h->cpu, h->size) || nocpu_pool_has(slot, h->serial);
}

static void nvnMemoryPoolFinalize(NvnPool *p)
{
    FIRST("nvnMemoryPoolFinalize");
    NvnPoolHost *host = pool_host(p);
    if (host) {
        if (pool_needs_service(host, p->slot)) {
            pool_block_call(p->slot, POOL_DESTROY);
        }
        nocpu_pend_pool_gone(p->slot); /* what is pending without a service call */
        __atomic_store_n(&host->used, 0, __ATOMIC_RELEASE);
        p->magic = 0;
    }
}

GETTER(nvnMemoryPoolMap, NvnPool, void *, o ? o->mem : NULL)
GETTER(nvnMemoryPoolGetFlags, NvnPool, int, o ? (int)o->flags : 0)

static void nvnMemoryPoolFlushMappedRange(const NvnPool *p, int64_t off, size_t n)
{
    watch_flushed(p, off, n);
    tiled_flush(p, off, n);
    cache_flush(p, off, n);
}

/* The CPU has lines the GPU's writes made stale: written back and dropped, as
   a flush does. */
static void nvnMemoryPoolInvalidateMappedRange(const NvnPool *p, int64_t start, size_t bytes)
{
    cache_flush(p, start, bytes);
}

static void no_buffer_address_log(const NvnPool *p, const void *caller)
{
    if (p && p->magic != NVN_POOL_MAGIC) {
        /* Not wrong: engines ask this of a pool object to see whether it is
           initialized. */
        LOG_SOME(2, O2N_INFO,
                 "NVN: nvnMemoryPoolGetBufferAddress before the pool's init, from 0x%lx: it "
                 "gets 0",
                 (unsigned long)(uintptr_t)caller);
        return;
    }
    LOG_SOME(4, O2N_ERR,
             "NVN: nvnMemoryPoolGetBufferAddress: the GPU does not see pool %u (flags 0x%x), "
             "about which 0x%lx asks",
             p ? p->slot : 0, p ? p->flags : 0, (unsigned long)(uintptr_t)caller);
}

/* 0 for a pool the GPU cannot reach. */
static uint64_t nvnMemoryPoolGetBufferAddress(const NvnPool *p)
{
    const uint64_t gpu = pool_gpu(p);
    const NvnPoolHost *h = gpu ? pool_host(p) : NULL;
    if (h && (h->flags & NVN_POOL_VIRTUAL)) {
        /* The game can add any offset to it: have all runs mapped, those to
           come too. */
        slot_addr(p->slot, 0, h->size, 0);
    }
    if (!gpu) {
        no_buffer_address_log(p, __builtin_return_address(0));
    }
    return gpu;
}

/* --- buffers ----------------------------------------------------------------------------------
 *
 * Offset and size are always read from the game's object: engines move a
 * buffer by writing into it. */

static void nvnBufferBuilderSetDefaults(NvnBufBuilder *b)
{
    BUILDER_RESET(b);
}
SETTER(nvnBufferBuilderSetDevice, NvnBufBuilder, void *, dev)

static void nvnBufferBuilderSetStorage(NvnBufBuilder *b, const NvnPool *p, int64_t off, size_t n)
{
    b->pool = p;
    b->off = off;
    b->size = n;
}

/* Raises *high to v (NvnCensus). */
static void census_high(uint64_t *high, uint64_t v)
{
    uint64_t was = __atomic_load_n(high, __ATOMIC_RELAXED);
    while (was < v && !__atomic_compare_exchange_n(high, &was, v, true, __ATOMIC_RELAXED,
                                                   __ATOMIC_RELAXED)) {
    }
}

static bool nvnBufferInitialize(NvnBuf *buf, const NvnBufBuilder *b)
{
    FIRST("nvnBufferInitialize");
    *buf = (NvnBuf){.magic = NVN_BUF_MAGIC, .pool = b->pool, .off = b->off, .size = b->size};
    NvnCensus *k = nvn_census(b->pool);
    COUNT(k->buf, 1);
    COUNT(k->buf_bytes, b->size);
    if (b->off >= 0) {
        census_high(&k->buf_high, (uint64_t)b->off + b->size);
    }
    return true;
}

static void nvnBufferFinalize(NvnBuf *buf)
{
    bool live = buf->magic == NVN_BUF_MAGIC;
    buf->magic = 0;
    if (live) {
        NvnCensus *k = nvn_census(buf->pool);
        COUNT(k->buf_freed, 1);
        COUNT(k->buf_freed_bytes, buf->size);
    }
}

static uint64_t nvnBufferGetAddress(const NvnBuf *buf)
{
    uint64_t gpu = pool_addr(buf->pool, buf->off, buf->size, NVN_RANGE_STANDIN);
    if (!gpu) {
        ONCE("NVN: nvnBufferGetAddress: the GPU does not see this buffer (in pool %u at 0x%lx, "
             "size 0x%lx)",
             buf->pool ? buf->pool->slot : 0, (unsigned long)buf->off, (unsigned long)buf->size);
    }
    return gpu;
}

GETTER(nvnBufferGetMemoryPool, NvnBuf, const NvnPool *, o->pool)
GETTER(nvnBufferGetSize, NvnBuf, size_t, (size_t)o->size)
GETTER(nvnBufferMap, NvnBuf, void *, o->pool ? o->pool->mem + o->off : NULL)

/* Ranges of a buffer are ranges of its pool. */
static void nvnBufferInvalidateMappedRange(const NvnBuf *b, int64_t start, size_t bytes)
{
    cache_flush(b->pool, b->off + start, bytes);
}

static void nvnBufferFlushMappedRange(const NvnBuf *b, int64_t start, size_t bytes)
{
    ft_count(FT_FLUSH);
    cache_flush(b->pool, b->off + start, bytes);
}

/* --- textures ---------------------------------------------------------------------------------- */

static void nvnTextureBuilderSetDefaults(NvnTexBuilder *b)
{
    FIRST("nvnTextureBuilderSetDefaults");
    BUILDER_RESET(b);
    b->target = NVN_TARGET_2D;
    b->width = b->height = b->depth = b->levels = 1;
}
SETTER(nvnTextureBuilderSetDevice, NvnTexBuilder, void *, dev)
SETTER(nvnTextureBuilderSetFlags, NvnTexBuilder, int, flags)
SETTER(nvnTextureBuilderSetTarget, NvnTexBuilder, int, target)
SETTER(nvnTextureBuilderSetFormat, NvnTexBuilder, int, format)
SETTER(nvnTextureBuilderSetWidth, NvnTexBuilder, int, width)
SETTER(nvnTextureBuilderSetHeight, NvnTexBuilder, int, height)
SETTER(nvnTextureBuilderSetDepth, NvnTexBuilder, int, depth)
SETTER(nvnTextureBuilderSetLevels, NvnTexBuilder, int, levels)
SETTER(nvnTextureBuilderSetSamples, NvnTexBuilder, int, samples)
SETTER(nvnTextureBuilderSetStride, NvnTexBuilder, int64_t, stride)
GETTER(nvnTextureBuilderGetWidth, NvnTexBuilder, int, o->width)
GETTER(nvnTextureBuilderGetHeight, NvnTexBuilder, int, o->height)

static void nvnTextureBuilderSetSize3D(NvnTexBuilder *b, int w, int h, int d)
{
    b->width = w;
    b->height = h;
    b->depth = d;
}

static void nvnTextureBuilderSetSize2D(NvnTexBuilder *b, int w, int h)
{
    nvnTextureBuilderSetSize3D(b, w, h, 1);
}

static void nvnTextureBuilderSetSize1D(NvnTexBuilder *b, int w)
{
    nvnTextureBuilderSetSize3D(b, w, 1, 1);
}

/* The two layout bytes a packaged texture has in its file; NULL: none. */
static void nvnTextureBuilderSetPackagedTextureLayout(NvnTexBuilder *b, const uint8_t *bytes)
{
    FIRST("nvnTextureBuilderSetPackagedTextureLayout");
    b->has_layout = bytes != NULL;
    if (b->has_layout) {
        o2n_memcpy(b->layout, bytes, sizeof(b->layout));
    }
}

static void nvnTextureBuilderSetStorage(NvnTexBuilder *b, const NvnPool *pool, int64_t start)
{
    b->off = start;
    b->pool = pool;
}

/* The texture a builder describes, not initialized. */
static NvnTex builder_tex(const NvnTexBuilder *b)
{
    NvnTex t = {.flags = b->flags,
                .target = b->target,
                .format = b->format,
                .width = b->width,
                .height = b->height,
                .depth = b->depth,
                .levels = b->levels,
                .samples = b->samples,
                .pool = b->pool,
                .off = b->off,
                .stride = b->stride,
                .layout = {b->layout[0], b->layout[1]},
                .has_layout = b->has_layout,
                .has_swizzle = b->has_swizzle,
                .dsmode = b->dsmode};
    o2n_memcpy(t.swizzle, b->swizzle, sizeof(t.swizzle));
    return t;
}

static bool builder_layout(const NvnTexBuilder *b, DkImageLayout *l)
{
    ensure_device();
    NvnTex t = builder_tex(b);
    return o2n_nvn_layout(&t, l);
}

/* A game allocates what this says, so it is never 0. */
static size_t nvnTextureBuilderGetStorageSize(const NvnTexBuilder *b)
{
    DkImageLayout l;
    return builder_layout(b, &l) ? (size_t)dkImageLayoutGetSize(&l) : 4096;
}

/* At least one GOB's bytes, a page for what has no layout. */
static size_t nvnTextureBuilderGetStorageAlignment(const NvnTexBuilder *b)
{
    DkImageLayout lay;
    const uint32_t align = builder_layout(b, &lay) ? dkImageLayoutGetAlignment(&lay) : 4096;
    return align > 512 ? align : 512;
}

/* --- the player's Texture size (texture_size) -----------------------------------------------------
 *
 * A texture with a side longer than the setting is drawn from its first
 * level that fits (or its last), and the memory of the levels before that is
 * given back. The deko3d image is the chain from that level, the cut, on
 * (o2n_nvn_layout_cut), where the full chain has it. Views and copies count
 * their levels from the cut (o2n_nvn_view); a copy to or from a level left
 * out, or a target there, is skipped (nvn_dk.c target_view). Nothing may
 * touch those bytes again, not even the conversion from Switch 2 order, or
 * the memory would be mapped again. The game is told nothing: storage size,
 * address and level count stay those of the full chain.
 *
 * tex_cut picks the textures: asset data only the game's loader writes, in
 * memory that can be given back with its data in it (o2n_nvn_may_drop; there
 * is nothing to gain elsewhere), and only after the self-test at boot has
 * tried a cut (nvn_selftest.c cut_test: g_nvn_tested.cut, and g_nvn_tested.cut_cpu
 * for pools the CPU may touch). In a pool the CPU may touch the data must be
 * there at nvnTextureInitialize; what is loaded later would be written over
 * the memory given back. The sampler's level of detail clamps count from the
 * cut as well. Runs on game threads. */
static uint32_t g_tex_size; /* the longest side to keep; 0: all levels */

uint32_t o2n_nvn_texture_size(void)
{
    return g_tex_size;
}

void o2n_nvn_set_texture_size(uint32_t longest)
{
    g_tex_size = longest;
}

/* The longest side a w x h texture may keep, 0: any. Textures of 4:1 and
   longer (sky strips, gradients) would get too low: 1024x128 clouds at 128
   are 128x16, blocky over all the sky. For them the setting limits the short
   side, but the long one stays within 512. From 512 on that is no
   difference. */
static uint32_t tex_limit(uint32_t w, uint32_t h)
{
    uint32_t limit = g_tex_size, ratio = w > h ? w / h : h / w;
    if (limit && limit < 512 && ratio >= 4) {
        uint64_t longer = (uint64_t)limit * ratio;
        limit = longer < 512 ? (uint32_t)longer : 512;
    }
    return limit;
}

/* Whether t is data from a file that nothing writes while it is in use. */
static bool cut_asset(const NvnTex *t, const NvnPool *p)
{
    const O2nNvnFormat *f = o2n_nvn_format(t->format);
    if (!f || !f->image || (f->image >= DkImageFormat_S8 && f->image <= DkImageFormat_ZF32_X24S8)) {
        return false;
    }
    bool compressed = f->image >= DkImageFormat_RGB_BC1 &&
                      f->image <= DkImageFormat_RGBA_ASTC_12x12_sRGB;
    if (!t->has_layout && (!compressed || (t->flags & NVN_TEX_MINIMAL_LAYOUT))) {
        return false;
    }
    if (!compressed && (t->flags & NVN_TEX_IMAGE)) {
        return false; /* a shader may store to it */
    }
    return !(t->flags & (NVN_TEX_LINEAR | NVN_TEX_LINEAR_RENDER_TARGET | NVN_TEX_COMPRESSIBLE |
                         NVN_TEX_DISPLAY | NVN_TEX_VIDEO_DECODE)) &&
           !(p->flags & (NVN_POOL_VIRTUAL | NVN_POOL_PHYSICAL | NVN_POOL_COMPRESSIBLE));
}

/* Whether the self-test allows a cut for storage at mem (3: it is running,
   and cuts anything). cpu: the CPU may touch the pool. */
static bool cut_allowed(const uint8_t *mem, bool cpu)
{
    uint8_t test = __atomic_load_n(&g_nvn_tested.cut, __ATOMIC_ACQUIRE);
    if (test == 3) {
        return true;
    }
    return test == 1 && (!cpu || __atomic_load_n(&g_nvn_tested.cut_cpu, __ATOMIC_ACQUIRE) == 1) &&
           o2n_nvn_may_drop((uint64_t)(uintptr_t)mem);
}

/* The first level whose longer side fits the limit, for a chain whose level 0
   does not fit; the last level if none does. */
static uint32_t first_level_within(uint32_t side, uint32_t limit, uint32_t levels)
{
    uint32_t level = 1;
    while (level + 1 < levels && side >> level > limit) {
        level++;
    }
    return level;
}

/* The bytes in front of level `cut` in the layout full of t's whole chain; 0
   if t cannot be cut there. The levels left out, as a chain of their own, and
   the rest have to make up the whole, both in whole GOBs. */
static uint64_t cut_offset(const NvnTex *t, const DkImageLayout *full, uint32_t cut)
{
    NvnTex part = *t;
    DkImageLayout l;
    part.levels = (int32_t)cut;
    if (!o2n_nvn_layout(&part, &l)) {
        return 0;
    }
    const uint64_t front = dkImageLayoutGetSize(&l);
    part.levels = t->levels;
    part.cut = (uint8_t)cut;
    if (!o2n_nvn_layout_cut(&part, &l)) {
        return 0;
    }
    const uint64_t rest = dkImageLayoutGetSize(&l), all = dkImageLayoutGetSize(full);
    const bool gobs = front % 512 == 0 && dkImageLayoutGetAlignment(full) == 512 &&
                      dkImageLayoutGetAlignment(&l) == 512;
    if (gobs && front + rest == all) {
        return front;
    }
    ONCE("NVN: a %ux%u texture (format 0x%x, %d levels) is not made smaller: beginning with "
         "level %u the layout differs from that of a texture of that size (0x%lx + 0x%lx of "
         "0x%lx bytes)",
         at_least_one(t->width), at_least_one(t->height), t->format, t->levels, cut,
         (unsigned long)front, (unsigned long)rest, (unsigned long)all);
    return 0;
}

/* Whether the n bytes at p begin with data. Memory never mapped has none, and
   is not touched. */
static bool data_there(const uint8_t *p, uint64_t n)
{
    n = n < SIG_BYTES ? n : SIG_BYTES;
    return page_mapped(p) && page_mapped(p + n - 1) && head_sig(p, n) != 0;
}

/* The level a new texture starts at, 0: it keeps all of its chain, whose
   layout is full. *skip: the bytes of the levels before. */
static uint32_t tex_cut(const NvnTex *t, const DkImageLayout *full, uint64_t *skip)
{
    *skip = 0;
    const uint32_t w = at_least_one(t->width), h = at_least_one(t->height);
    const uint32_t longer = w > h ? w : h, limit = tex_limit(w, h);
    const bool too_long = limit && longer > limit;
    if (!too_long || t->target != NVN_TARGET_2D || t->levels < 2 || t->samples > 1) {
        return 0;
    }
    const NvnPool *const p = t->pool;
    if (!p || !p->mem || t->off < 0 || !cut_asset(t, p)) {
        return 0;
    }
    const uint8_t *const storage = p->mem + t->off;
    const bool cpu = !(p->flags & NVN_POOL_CPU_NO_ACCESS);
    if (!cut_allowed(storage, cpu)) {
        return 0;
    }
    const uint32_t cut = first_level_within(longer, limit, (uint32_t)t->levels);
    const uint64_t front = cut_offset(t, full, cut);
    /* In a pool the CPU sees, data that is not there yet would be written over
       the memory given back. */
    if (!front || (cpu && !data_there(storage + front, dkImageLayoutGetSize(full) - front))) {
        return 0;
    }
    *skip = front;
    return cut;
}

/* The return addresses of the game functions above an entry point, from the
   chain of frame records (x29) that starts at fp, the entry's own; stops
   where the chain does not go up the stack. The census tells a texture's
   maker by them, as the nearest are often wrappers that all calls share. */
static void game_callers(const void *fp, uint64_t *out, uint32_t n)
{
    MemoryInfo stack;
    u32 page;
    if (!fp || R_FAILED(svcQueryMemory(&stack, &page, (u64)(uintptr_t)fp))) {
        return;
    }
    uint64_t at = (uint64_t)(uintptr_t)fp, end = stack.addr + stack.size;
    for (uint32_t i = 0; i < n; i++) {
        uint64_t next = *(const uint64_t *)(uintptr_t)at;
        if (next <= at || next - at > 0x40000 || (next & 15) || next + 16 > end) {
            return;
        }
        out[i] = ((const uint64_t *)(uintptr_t)next)[1];
        at = next;
    }
}

/* The game made a smaller texture of the same format in an object it used
   before (old), over the same memory: a scene target it lowers in place. The
   first size goes along in rec, for the scene upscaler (nvn_dk.c
   scene_stretch). old may be finalized: only its magic is cleared then. */
static void tex_keep_full_size(NvnTex *rec, const NvnTex *old)
{
    if ((old->magic != NVN_TEX_MAGIC && old->magic != 0) || !old->slot || !rec->pool ||
        old->pool != rec->pool || old->off != rec->off || old->format != rec->format ||
        old->target != rec->target || rec->width <= 0 || rec->height <= 0) {
        return;
    }
    uint32_t full_w = old->full_w ? old->full_w : (uint32_t)old->width;
    uint32_t full_h = old->full_h ? old->full_h : (uint32_t)old->height;
    uint32_t w = (uint32_t)rec->width, h = (uint32_t)rec->height;
    const bool smaller = w <= full_w && h <= full_h && (w != full_w || h != full_h);
    if (smaller && full_w <= UINT16_MAX && full_h <= UINT16_MAX) {
        rec->full_h = (uint16_t)full_h;
        rec->full_w = (uint16_t)full_w;
    }
}

/* What has to happen before a new texture's memory block is made: the levels
   to leave out (rec->cut, and their bytes in *skip), and the conversion where
   the CPU cannot get at the storage later. Returns that conversion's id for
   nocpu_pend_bind, 0 if there is none. */
static uint32_t tex_before_block(NvnTex *rec, uint64_t *skip)
{
    const NvnPool *p = rec->pool;
    if (!p || p->magic != NVN_POOL_MAGIC) {
        return 0;
    }
    /* The layout is only worked out for textures that may need either. */
    const bool hidden = p->flags & NVN_POOL_CPU_NO_ACCESS;
    const uint32_t most = rec->levels > 1 ? g_tex_size : 0;
    if (!hidden && (!most || ((uint32_t)rec->width <= most && (uint32_t)rec->height <= most))) {
        return 0;
    }
    DkImageLayout full;
    if (!o2n_nvn_layout(rec, &full)) {
        return 0;
    }
    rec->cut = (uint8_t)tex_cut(rec, &full, skip);
    return hidden ? nocpu_convert(rec, *skip, dkImageLayoutGetSize(&full)) : 0;
}

/* Makes the texture b describes. The image and its number are the service
   thread's; what the CPU has to convert is done here, before and after. */
static bool nvnTextureInitialize(NvnTex *t, const NvnTexBuilder *b)
{
    FIRST("nvnTextureInitialize");
    ensure_device(); /* the layouts need it */
    NvnTex rec = builder_tex(b);
    tex_keep_full_size(&rec, t);
    uint64_t skip = 0;
    const uint32_t pending = tex_before_block(&rec, &skip);

    uint64_t callers[NVN_TEX_CALLERS] = {0};
    game_callers(__builtin_frame_address(0), callers, NVN_TEX_CALLERS);
    NvnCall c = {.op = NC_TEX_INIT, .p = {&rec, callers}};
    c.a[3] = (uint64_t)(uintptr_t)__builtin_return_address(0);
    const bool made = rpc(&c) == 0;
    /* The service thread's answer: number, storage bytes, GPU address. */
    nocpu_pend_bind(pending, made ? (uint32_t)c.a[0] : 0);
    if (!made) {
        *t = (NvnTex){0};
        return false;
    }
    rec.magic = NVN_TEX_MAGIC;
    rec.slot = (uint32_t)c.a[0];
    rec.storage_size = c.a[1];
    rec.gpu = c.a[2];
    o2n_memcpy(t, &rec, sizeof(rec));

    const bool asset = asset_tex(&rec), candidate = tiled_add(&rec, asset, skip);
    if (asset) {
        if (candidate) {
            tiled_init(&rec, skip);
        }
        watch_add(&rec, skip); /* it compares later with the converted storage */
    }
    return true;
}

NvnTopGone g_nvn_top;

/* A texture goes that the census may have in its list of largest kinds. */
static void top_kind_gone(const NvnTexHost *h)
{
    const uint32_t row = h->top_kind - 1u; /* 0 stands for none */
    if (row < NVN_TOP_KINDS && COUNTED(g_nvn_top.gen[row]) == h->top_gen) {
        COUNT(g_nvn_top.freed[row], 1);
        COUNT(g_nvn_top.freed_bytes[row], h->bytes);
    }
}

/* Slot `slot`, of host h, is free again once nothing draws with it. Queued
   submits may still, and so may commands the game recorded and has yet to
   submit (on the console they hold its address): the service thread keeps the
   image for those (nvn_dk.c tex_fini). Only if that thread is stuck is the slot
   freed here. */
static void tex_slot_leave(uint32_t slot, NvnTexHost *h)
{
    NvnCall c = {.op = NC_TEX_FINI, .a = {slot}};
    if (!post(&c, NULL, 0, 4) && rpc(&c)) {
        h->ok = 0;
        __atomic_store_n(&h->used, 0, __ATOMIC_RELEASE);
    }
}

static void nvnTextureFinalize(NvnTex *t)
{
    if (t->magic == NVN_TEX_MAGIC) {
        tiled_drop(t, false);
        nocpu_pend_tex_gone(t, false);
        NvnCensus *const of_pool = nvn_census(t->pool);
        COUNT(of_pool->tex_freed, 1);
        COUNT(of_pool->tex_freed_bytes, t->storage_size);
        NvnTexHost *const h = nvn_tex_host(t->slot);
        if (h) {
            top_kind_gone(h);
            tex_slot_leave(t->slot, h);
        }
    }
    t->magic = 0;
}

GETTER(nvnTextureGetWidth,
 NvnTex, int, o->width)
GETTER(nvnTextureGetHeight, NvnTex, int, o->height)
GETTER(nvnTextureGetFormat, NvnTex, int, (int)o->format)
GETTER(nvnTextureGetFlags, NvnTex, int, (int)o->flags)
GETTER(nvnTextureGetTarget, NvnTex, int, (int)o->target)
GETTER(nvnTextureGetStorageSize, NvnTex, int, (int)o->storage_size)

/* --- texels read and written by the CPU ------------------------------------------------------- */

/* A linear texture's texels at region r: rows of *bytes, *row apart. NULL for
   any other texture. */
static uint8_t *texel_base(const NvnTex *t, const NvnCopyRegion *r, size_t *row, size_t *bytes)
{
    if (!r || !t->pool || t->stride <= 0 ||
        !(t->flags & (NVN_TEX_LINEAR | NVN_TEX_LINEAR_RENDER_TARGET))) {
        return NULL;
    }
    size_t stride = (size_t)t->stride, texel = stride / at_least_one(t->width);
    if (!texel) {
        return NULL;
    }
    *row = stride;
    *bytes = (size_t)r->width * texel;
    return t->pool->mem + t->off + (size_t)r->y * stride + (size_t)r->x * texel;
}

/* Who reads and writes texels, how often and how long it takes, by the
   game's call site and texture: for the frame pacing summary. */
NvnTexelSite g_nvn_texel_sites[NVN_TEXEL_SITES];
uint64_t g_nvn_texel_sites_full;

enum {
    TEXELS_LINEAR = 0, /* copied by the CPU */
    TEXELS_GPU = 1,    /* a GPU copy, waited for */
    TEXELS_TILED = 2   /* a block-linear texture read by the CPU (bl_cpu_read) */
};

/* The entry for calls of this kind on t from lr, a new one if there is none;
   NULL if the table is full. Two threads here at once may both add the same
   site; the log then has it twice. */
static NvnTexelSite *texel_site(const NvnTex *t, uint64_t lr, uint32_t kind)
{
    enum { UNUSED, FILLING, READY }; /* NvnTexelSite.state */
    NvnTexelSite *const end = &g_nvn_texel_sites[NVN_TEXEL_SITES], *spare = NULL;
    const uint32_t slot = t && t->magic == NVN_TEX_MAGIC ? t->slot : 0;
    for (NvnTexelSite *e = g_nvn_texel_sites; e < end; e++) {
        const uint32_t state = __atomic_load_n(&e->state, __ATOMIC_ACQUIRE);
        if (state == READY && e->kind == kind && e->slot == slot && e->lr == lr) {
            return e;
        }
        if (state == UNUSED && !spare) {
            spare = e;
        }
    }

    for (; spare && spare < end; spare++) {
        uint32_t state = UNUSED;
        if (!__atomic_compare_exchange_n(&spare->state, &state, FILLING, false, __ATOMIC_ACQ_REL,
                                         __ATOMIC_RELAXED)) {
            continue; /* another thread was faster */
        }
        spare->kind = kind;
        spare->slot = slot;
        spare->lr = lr;
        spare->format = spare->width = spare->height = 0;
        if (t) {
            spare->format = t->format;
            spare->width = (uint32_t)t->width;
            spare->height = (uint32_t)t->height;
        }
        spare->ns = spare->texels = spare->calls = spare->calls_all = 0;
        __atomic_store_n(&spare->state, READY, __ATOMIC_RELEASE);
        return spare;
    }
    return NULL;
}

/* A texel call from lr that began at tick `start` is done; how: TEXELS_*. */
static void texel_count(const NvnTex *t, const NvnCopyRegion *r, uint64_t lr, bool read,
                        uint32_t how, uint64_t start)
{
    const uint64_t took = armTicksToNs(armGetSystemTick() - start);
    const NvnCopyRegion none = {0}, *const region = r ? r : &none;
    const int32_t w = region->width, h = region->height;
    NvnTexelSite *const site = texel_site(t, lr, how << 1 | (read ? 1u : 0u));
    if (site) {
        site->rw = (uint32_t)w;
        site->rh = (uint32_t)h;
        COUNT(site->calls, 1);
        COUNT(site->calls_all, 1);
        COUNT(site->ns, took);
        if (w > 0 && h > 0) {
            COUNT(site->texels, (uint64_t)w * (uint64_t)h);
        }
    } else {
        COUNT(g_nvn_texel_sites_full, 1);
    }
}

/* nvnTextureReadTexels of block-linear textures by the CPU. A GPU copy
   (NC_TEXELS) holds the game's thread and the service thread for a round
   trip; without a queue of its own it even waits for all submits before it,
   tens of ms when the GPU is the slow part. NVN itself reads the storage with
   the CPU, and so can we: it is the game's pool memory, only seen by the GPU
   through deko3d's blocks. For level 0 of 2D textures in formats that are not
   compressed.
   What is not certain is the block height, so the first whole reads of a
   texture still go through the GPU, and their result is compared with CPU
   reads at every block height (bl_check). One match alone settles it;
   whatever this does not understand stays with the GPU.
   As on the console the game has to have waited for the GPU itself. That is
   not checked: the CPU sees memory as it is now, the GPU copy came after all
   work queued before it. */
#define BL_CHECK_MAX 0x10000u /* largest texture that is checked, in bytes */
#define BL_TRIES 8            /* checks without an answer until it is given up */
#define BL_GOB_WIDE 64u       /* bytes */

enum { BL_UNKNOWN = 0, BL_CPU = 1, BL_GPU = 2 }; /* NvnTexHost.read.state */

/* For one check at a time (g_bl_busy; another read meanwhile goes unchecked):
   the storage as the service thread copied it straight after the GPU copy,
   since a texture the game draws each frame has changed by the time the game's
   thread could look; and what the CPU reads from that. */
static uint8_t g_bl_raw[BL_CHECK_MAX], g_bl_try[BL_CHECK_MAX];
static uint32_t g_bl_busy;
static uint32_t g_bl_cpu, g_bl_gpu; /* textures settled either way, for the log */

/* Level 0 of a texture the CPU can read. */
typedef struct {
    NvnTexHost *h;       /* the runtime's record of it */
    const uint8_t *base; /* its storage */
    uint32_t texel, width, rows; /* bytes per texel; bytes per row of texels */
} BlTex;

/* Bytes per texel of an NVN format, 0 if it has none for the CPU to read:
   unknown, compressed blocks, or not 1, 2, 4, 8 or 16. */
static uint32_t bl_texel(uint32_t format)
{
    const O2nNvnFormat *const f = o2n_nvn_format(format);
    uint32_t bw = 0, bh = 0;
    const uint32_t bytes = f && f->image ? o2n_dk_format_block(f->image, &bw, &bh) : 0;
    const bool single = bw == 1 && bh == 1 && bytes <= 16 && (bytes & (bytes - 1)) == 0;
    return single ? bytes : 0;
}

/* Whether [at, at + n) is a part of the first `size`. */
static bool bl_inside(int32_t at, int32_t n, uint32_t size)
{
    return at >= 0 && n > 0 && (uint32_t)at + (uint32_t)n <= size;
}

/* What of t itself keeps the CPU from reading it, NULL if nothing does. */
static const char *bl_tex_refused(const NvnTex *t)
{
    enum { FLAT = 1u << NVN_TARGET_2D | 1u << NVN_TARGET_RECTANGLE };
    if (t->pool->flags & NVN_POOL_CPU_NO_ACCESS) {
        return "its pool has no CPU access";
    }
    if (t->cut) {
        return "its larger levels are left out (texture_size)";
    }
    const bool flat = t->target < 32 && (FLAT >> t->target & 1) && t->samples <= 1;
    const bool blocks = !(t->flags & (NVN_TEX_LINEAR_RENDER_TARGET | NVN_TEX_LINEAR));
    return flat && blocks ? NULL : "not a 2D texture of one sample";
}

/* Fills *b if region r of t can be read by the CPU: NULL, or the reason why
   not. */
static const char *bl_tex(const NvnTex *t, const NvnView *v, const NvnCopyRegion *r, BlTex *b)
{
    const NvnPool *const pool = t && t->magic == NVN_TEX_MAGIC ? t->pool : NULL;
    if (!r || !pool || pool->magic != NVN_POOL_MAGIC || !pool->mem || t->off < 0) {
        return "no texture, pool or region";
    }
    const char *const refused = bl_tex_refused(t);
    if (refused) {
        return refused;
    }
    const uint32_t set = v ? v->set : 0;
    if ((set & NVN_VIEW_LEVELS) && v->base_level) {
        return "a level other than 0";
    }
    const uint32_t texel = bl_texel(t->format);
    if (!texel || ((set & NVN_VIEW_FORMAT) && bl_texel(v->format) != texel)) {
        return "its format has compressed blocks, or its view counts texels of another size";
    }
    const uint32_t width = at_least_one(t->width), rows = at_least_one(t->height);
    if (!bl_inside(r->x, r->width, width) || !bl_inside(r->y, r->height, rows) ||
        !bl_inside(r->z, r->depth, 1)) {
        return "part of the region is not in the texture, or not in layer 0";
    }
    NvnTexHost *const h = nvn_tex_host(t->slot);
    if (!h || !h->ok || h->buffer) {
        return "no deko3d image";
    }
    *b = (BlTex){
        .h = h, .base = pool->mem + t->off, .texel = texel, .width = width * texel, .rows = rows};
    return NULL;
}

/* A line for each of the first 8 textures that bl_tex refuses, which stay
   with the GPU. */
static void bl_refused_log(const NvnTex *t, const NvnCopyRegion *r, const char *why)
{
    static uint32_t lines;
    static const NvnCopyRegion none;
    NvnTexHost *const h = t && t->magic == NVN_TEX_MAGIC ? nvn_tex_host(t->slot) : NULL;
    if (!h || h->read.why || __atomic_fetch_add(&lines, 1, __ATOMIC_RELAXED) >= 8) {
        return;
    }
    h->read.why = 1;
    r = r ? r : &none;
    O2N_INFO("NVN: texture %u (%dx%d, format 0x%x, target %u, %d sample(s)): its texels are "
             "still read through the GPU: %s (region %d,%d,%d %dx%dx%d)",
             t->slot, t->width, t->height, t->format, t->target, t->samples, why, r->x, r->y, r->z,
             r->width, r->height, r->depth);
}

/* nvnTextureReadTexels by the CPU, if the texture is known to allow it. */
static bool bl_cpu_read(const NvnTex *t, const NvnView *v, const NvnCopyRegion *r, void *out)
{
    BlTex b;
    const char *const refused = bl_tex(t, v, r, &b);
    if (refused) {
        bl_refused_log(t, r, refused);
        return false;
    }
    const bool known = __atomic_load_n(&b.h->read.state, __ATOMIC_ACQUIRE) == BL_CPU;
    if (known) {
        const uint32_t tile = b.h->read.tile_h;
        if (t->pool->flags & NVN_POOL_CPU_CACHED) {
            /* The CPU may still hold lines from before the GPU wrote. */
            const uint64_t tiled = o2n_bl_size(b.width, b.rows, tile), all = t->storage_size;
            dcache_flush((void *)b.base, all < tiled ? all : tiled);
        }
        o2n_bl_read(b.base, b.width, tile, (uint32_t)r->x * b.texel, (uint32_t)r->y,
                    (uint32_t)r->width * b.texel, (uint32_t)r->height, out);
    }
    return known;
}

/* Whether this read, by the GPU, can settle the texture (bl_check): it takes
   all of level 0. How many bytes of the storage that needs, else 0. */
static uint64_t bl_check_span(const NvnTex *t, const NvnView *v, const NvnCopyRegion *r, BlTex *b)
{
    if (bl_tex(t, v, r, b) || __atomic_load_n(&b->h->read.state, __ATOMIC_ACQUIRE) != BL_UNKNOWN) {
        return 0;
    }
    bool whole = !r->x && !r->y && (uint32_t)r->width * b->texel == b->width &&
                 (uint32_t)r->height == b->rows;
    if (!whole || (uint64_t)b->width * b->rows > BL_CHECK_MAX) {
        return 0;
    }
    return t->storage_size < BL_CHECK_MAX ? t->storage_size : BL_CHECK_MAX;
}

/* How the CPU's reads of one storage compare with the GPU's copy of it. */
typedef struct {
    uint32_t matches;      /* block heights that gave the very same bytes */
    uint32_t tile;         /* the height that gave the most, the lowest of those */
    uint64_t same, of;     /* how many bytes that were, of all */
    bool varied;           /* the copy has more than one byte value */
} BlFit;

/* Whether n bytes at p, at least one, are not all alike. */
static bool bl_varied(const uint8_t *p, uint64_t n)
{
    return o2n_memcmp(p, p + 1, n - 1) != 0;
}

/* Reads level 0 from g_bl_raw, of which the first span bytes are there, at
   every block height from 1 to 32 GOBs, and compares it with got. */
static BlFit bl_fit(const BlTex *b, const uint8_t *got, uint64_t span)
{
    BlFit fit = {.of = (uint64_t)b->width * b->rows};
    fit.varied = bl_varied(got, fit.of);
    if (!fit.varied) {
        return fit;
    }
    for (uint32_t tile = 0; tile <= DkTileSize_ThirtyTwoGobs; tile++) {
        if (o2n_bl_size(b->width, b->rows, tile) > span) {
            continue;
        }
        o2n_bl_read(g_bl_raw, b->width, tile, 0, 0, b->width, b->rows, g_bl_try);
        uint64_t same = 0;
        for (uint64_t i = 0; i < fit.of; i++) {
            same += g_bl_try[i] == got[i];
        }
        fit.matches += same == fit.of;
        if (same > fit.same) {
            fit.same = same;
            fit.tile = tile;
        }
    }
    return fit;
}

/* The two lines a texture can get when it is settled, each for the first 8. */
static void bl_cpu_log(const NvnTex *t, const BlTex *b, const BlFit *fit)
{
    /* With the heights deko3d was asked for: which one the GPU uses for a level
       lower than a block is not known (blocklinear.h). */
    const uint32_t set = nvn_tile_h(t);
    O2N_INFO("NVN: texture %u (%dx%d, format 0x%x): the CPU reads its texels itself from "
             "now on; blocks of %u GOB(s) gave the bytes of a GPU copy%s (the image was "
             "made with %u, or 1 for a minimal layout; %u for its height)",
             t->slot, t->width, t->height, t->format, 1u << fit->tile,
             b->width <= BL_GOB_WIDE ? " (any would: it is one GOB wide)" : "", 1u << set,
             1u << o2n_bl_level_tile_h(set, b->rows));
}

static void bl_gpu_log(const NvnTex *t, const BlFit *fit)
{
    const char *const why = !fit->varied   ? "the last check saw one byte value only"
                            : fit->matches ? "the last check fitted more than one block height"
                                           : "the last check fitted no block height";
    O2N_ERR("NVN: texture %u (%dx%d, format 0x%x): the GPU goes on copying its texels for "
            "reads: %s (best: blocks of %u GOB(s), %lu bytes of %lu the same; storage of "
            "%lu bytes)",
            t->slot, t->width, t->height, t->format, why, 1u << fit->tile,
            (unsigned long)fit->same, (unsigned long)fit->of, (unsigned long)t->storage_size);
}

/* The GPU copied level 0 to got; g_bl_raw has the first span bytes of the
   storage it came from. One block height that reads the same: the CPU reads
   this texture from now on. Several are fine if the texture is a single GOB
   wide, as they are all the same then. Otherwise (several, none, or all bytes
   alike) this check said nothing. */
static void bl_check(const NvnTex *t, const BlTex *b, const uint8_t *got, uint64_t span)
{
    NvnTexHost *const h = b->h;
    const BlFit fit = bl_fit(b, got, span);
    if (fit.matches == 1 || (fit.matches && b->width <= BL_GOB_WIDE)) {
        h->read.tile_h = (uint8_t)fit.tile;
        __atomic_store_n(&h->read.state, BL_CPU, __ATOMIC_RELEASE);
        if (COUNT(g_bl_cpu, 1) <= 8) {
            bl_cpu_log(t, b, &fit);
        }
    } else if (++h->read.tries >= BL_TRIES) {
        __atomic_store_n(&h->read.state, BL_GPU, __ATOMIC_RELEASE);
        if (COUNT(g_bl_gpu, 1) <= 8) {
            bl_gpu_log(t, &fit);
        }
    }
}

static uint32_t tex_slot(const NvnTex *t)
{
    return t->magic == NVN_TEX_MAGIC ? t->slot : 0;
}

static void copy_rows(uint8_t *dst, size_t dst_row, const uint8_t *src, size_t src_row,
                      size_t bytes, int rows)
{
    for (; rows > 0; rows--, dst += dst_row, src += src_row) {
        o2n_memcpy(dst, src, bytes);
    }
}

static void nvnTextureWriteTexels(const NvnTex *t, const NvnView *v, const NvnCopyRegion *r,
                                  const void *src)
{
    const uint64_t start = armGetSystemTick();
    tex_gpu_written(t, "nvnTextureWriteTexels");
    uint32_t how = TEXELS_LINEAR;
    size_t row, bytes;
    uint8_t *const dst = texel_base(t, r, &row, &bytes);
    if (!dst) {
        FIRST("nvnTextureWriteTexels, by the GPU as the texture is block-linear");
        NvnCall copy = {.op = NC_TEXELS, .a = {[1] = tex_slot(t)}, .p = {v, r, src}};
        rpc(&copy);
        how = TEXELS_GPU;
    } else {
        copy_rows(dst, row, src, bytes, bytes, r->height);
    }
    texel_count(t, r, (uint64_t)(uintptr_t)__builtin_return_address(0), false, how, start);
}

/* ReadTexels by a GPU copy on the service thread, which may settle how the
   CPU can do it the next time. */
static void read_texels_gpu(const NvnTex *t, const NvnView *v, const NvnCopyRegion *r, void *out)
{
    NvnCall copy = {.op = NC_TEXELS, .a = {[1] = tex_slot(t), [2] = 1}, .p = {v, r}, .out = {out}};
    BlTex b;
    const uint64_t span = bl_check_span(t, v, r, &b);
    const bool check = span && !__atomic_exchange_n(&g_bl_busy, 1, __ATOMIC_ACQUIRE);
    if (check) { /* also copy the storage's first bytes */
        copy.out[1] = g_bl_raw;
        copy.a[3] = (uint64_t)(uintptr_t)b.base;
        copy.a[4] = span;
    }
    const bool done = rpc(&copy) == 0;
    if (!check) {
        return;
    }
    if (done) {
        bl_check(t, &b, out, span);
    }
    __atomic_store_n(&g_bl_busy, 0, __ATOMIC_RELEASE);
}

static void nvnTextureReadTexels(const NvnTex *t, const NvnView *v, const NvnCopyRegion *r,
                                 void *out)
{
    const uint64_t start = armGetSystemTick();
    const uint64_t lr = (uint64_t)(uintptr_t)__builtin_return_address(0);
    uint32_t how = TEXELS_LINEAR;
    size_t row, bytes;
    const uint8_t *src = texel_base(t, r, &row, &bytes);
    if (src) {
        copy_rows(out, bytes, src, row, bytes, r->height);
    } else if (bl_cpu_read(t, v, r, out)) {
        how = TEXELS_TILED;
    } else {
        FIRST("nvnTextureReadTexels on a tiled texture (the GPU copies it)");
        read_texels_gpu(t, v, r, out);
        how = TEXELS_GPU;
    }
    texel_count(t, r, lr, true, how, start);
}

/* Both do the whole storage, whatever the view and region. */
static void nvnTextureInvalidateTexels(const NvnTex *t, const NvnView *view,
                                       const NvnCopyRegion *part)
{
    (void)part;
    (void)view;
    cache_flush(t->pool, t->off, (size_t)t->storage_size);
}

static void nvnTextureFlushTexels(const NvnTex *t, const NvnView *view, const NvnCopyRegion *part)
{
    nvnTextureInvalidateTexels(t, view, part);
}

/* --- texture views -------------------------------------------------------------------------------- */

static void nvnTextureViewSetDefaults(NvnView *v)
{
    *v = (NvnView){0};
}

/* Each part of a view counts once its bit is in `set`. */
static void nvnTextureViewSetTarget(NvnView *v, int target)
{
    v->target = (uint8_t)target;
    v->set |= NVN_VIEW_TARGET;
}

static void nvnTextureViewSetFormat(NvnView *v, int format)
{
    v->format = (uint16_t)format;
    v->set |= NVN_VIEW_FORMAT;
}

static void nvnTextureViewSetLayers(NvnView *v, int first, int count)
{
    v->nlayers = (uint16_t)count;
    v->min_layer = (uint16_t)first;
    v->set |= NVN_VIEW_LAYERS;
}

static void nvnTextureViewSetLevels(NvnView *v, int first, int count)
{
    v->nlevels = (uint8_t)count;
    v->base_level = (uint8_t)first;
    v->set |= NVN_VIEW_LEVELS;
}

static void nvnTextureViewSetSwizzle(NvnView *v, int r, int g, int b, int a)
{
    const int channel[4] = {r, g, b, a};
    v->set |= NVN_VIEW_SWIZZLE;
    for (int i = 0; i < 4; i++) {
        v->swizzle[i] = (uint8_t)channel[i];
    }
}

static void nvnTextureViewSetDepthStencilMode(NvnView *v, int mode)
{
    v->dsmode = (uint8_t)mode;
    v->set |= NVN_VIEW_DSMODE;
}

/* --- texture and sampler pools ----------------------------------------------------------------------- */

#define DESC_SIZE 32u
_Static_assert(sizeof(DkImageDescriptor) == DESC_SIZE && sizeof(DkSamplerDescriptor) == DESC_SIZE,
               "descriptors");

/* The descriptor of an id in the game's memory, NULL if it is outside. */
static uint8_t *desc_at(const NvnDescPool *dp, int id)
{
    if (!dp || !dp->pool || id < 0 || id >= dp->n) {
        return NULL;
    }
    uint64_t off = (uint64_t)dp->off + (uint64_t)id * DESC_SIZE;
    return off + DESC_SIZE <= dp->pool->size ? dp->pool->mem + off : NULL;
}

/* To be called when n descriptors from id on were written. */
static void desc_flush(const NvnDescPool *dp, int id, int n)
{
    cache_flush(dp->pool, dp->off + (int64_t)id * DESC_SIZE, (size_t)n * DESC_SIZE);
}

/* A new pool of n descriptors. The first ones belong to NVN's driver and get
   the placeholder. */
static void desc_pool_init(NvnDescPool *dp, const NvnPool *p, int64_t off, int n,
                           const void *placeholder)
{
    ensure_device();
    *dp = (NvnDescPool){.pool = p, .off = off, .n = n, .magic = NVN_DPOOL_MAGIC};
    if (!g_nvn_dummy.ok) {
        return;
    }
    int reserved = n < NVN_RESERVED_DESCRIPTORS ? n : NVN_RESERVED_DESCRIPTORS;
    for (int id = 0; id < reserved; id++) {
        uint8_t *d = desc_at(dp, id);
        if (d) {
            o2n_memcpy(d, placeholder, DESC_SIZE);
        }
    }
    desc_flush(dp, 0, reserved);
}

/* The game's texture pools (it has one or two), which tex_skip looks
   through. */
#define TEX_POOLS 8u
static NvnDescPool *g_tex_pools[TEX_POOLS];

static bool nvnTexturePoolInitialize(NvnDescPool *tp, const NvnPool *p, int64_t off, int n)
{
    FIRST("nvnTexturePoolInitialize");
    desc_pool_init(tp, p, off, n, &g_nvn_dummy.texture);
    for (uint32_t i = 0; i < TEX_POOLS; i++) {
        NvnDescPool *was = NULL;
        if (__atomic_compare_exchange_n(&g_tex_pools[i], &was, tp, false, __ATOMIC_ACQ_REL,
                                        __ATOMIC_ACQUIRE) ||
            was == tp) {
            break;
        }
    }
    return true;
}

static void nvnTexturePoolFinalize(NvnDescPool *tp)
{
    for (uint32_t i = 0; i < TEX_POOLS; i++) {
        NvnDescPool *was = tp;
        __atomic_compare_exchange_n(&g_tex_pools[i], &was, NULL, false, __ATOMIC_ACQ_REL,
                                    __ATOMIC_ACQUIRE);
    }
    tp->magic = 0;
}

GETTER(nvnTexturePoolGetMemoryPool, NvnDescPool, const NvnPool *, o->pool)
GETTER(nvnTexturePoolGetMemoryOffset, NvnDescPool, int64_t, o->off)
GETTER(nvnTexturePoolGetSize, NvnDescPool, int, o->n)

/* Which texture and view each id was registered with (nvn_reg_find): pages
   of entries, given to a range of ids at its first registration. */
uint16_t g_nvn_reg_img_dir[NVN_REG_IDS >> NVN_REG_PAGE_BITS]; /* range -> page, 0: none */
NvnRegEntry g_nvn_reg_img[NVN_REG_IMG_PAGES * NVN_REG_PAGE];
uint16_t g_nvn_reg_tex_dir[NVN_REG_IDS >> NVN_REG_PAGE_BITS];
NvnRegEntry g_nvn_reg_tex[NVN_REG_TEX_PAGES * NVN_REG_PAGE];

static NvnRegEntry *reg_in_page(bool image, uint32_t page, uint32_t id)
{
    NvnRegEntry *all = image ? g_nvn_reg_img : g_nvn_reg_tex;
    return &all[(page - 1) * NVN_REG_PAGE + id % NVN_REG_PAGE];
}

/* Gives the range of ids that *dir stands for a page of the table. Returns its
   number, 0 if all are taken. */
static uint32_t reg_page_take(bool image, uint16_t *dir)
{
    static uint32_t taken[2]; /* pages: textures, images */
    const uint32_t pages = image ? NVN_REG_IMG_PAGES : NVN_REG_TEX_PAGES;
    /* The load keeps the count from running on once all are taken. */
    const uint32_t mine = COUNTED(taken[image]) < pages ? COUNT(taken[image], 1) : 0;
    if (!mine || mine > pages) {
        return 0;
    }
    uint16_t was = 0;
    const bool first = __atomic_compare_exchange_n(dir, &was, (uint16_t)mine, false,
                                                   __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
    return first ? mine : was; /* another thread's page; mine stays unused */
}

/* The entry of an id to write to; NULL if all pages are taken. */
static NvnRegEntry *reg_entry(bool image, uint32_t id)
{
    if (id >= NVN_REG_IDS) {
        return NULL;
    }
    uint16_t *const dir = (image ? g_nvn_reg_img_dir : g_nvn_reg_tex_dir) + id / NVN_REG_PAGE;
    uint32_t page = __atomic_load_n(dir, __ATOMIC_ACQUIRE);
    page = page ? page : reg_page_take(image, dir);
    if (!page) {
        ONCE("NVN: no room for more %s registrations (%u ranges of %u ids are in use): id %u and "
             "others outside those ranges have no name in the diagnostics",
             image ? "image" : "texture", image ? NVN_REG_IMG_PAGES : NVN_REG_TEX_PAGES,
             NVN_REG_PAGE, id);
        return NULL;
    }
    return reg_in_page(image, page, id);
}

/* Whether the layers of such a texture can be chosen by a view. */
static bool layered_target(uint32_t target)
{
    switch (target) {
    case NVN_TARGET_1D_ARRAY:
    case NVN_TARGET_2D_ARRAY:
    case NVN_TARGET_2D_MULTISAMPLE_ARRAY:
    case NVN_TARGET_CUBEMAP_ARRAY:
        return true;
    default:
        return false;
    }
}

/* Keeps a view that is about to be registered inside its image: deko3d's
   release build checks nothing there (for targets and copies nvn_dk.c
   view_fits does). A layer offset past the end makes the descriptor start
   behind the image, with a layer count that wraps to thousands; too many
   layers or levels let the shader read on behind it: a page fault of the
   texture unit either way. */
static void view_keep_inside(uint32_t slot, const NvnView *v, DkImageView *view)
{
    const NvnTexHost *h = v ? nvn_tex_host(slot) : NULL;
    if (!h || !h->ok) {
        return; /* without a game view it is the image's own */
    }
    const uint32_t layer = view->layerOffset, layers = view->layerCount;
    const uint32_t level = view->mipLevelOffset;
    bool cut = false;
    if ((v->set & NVN_VIEW_LAYERS) && h->layers && layered_target(h->target)) {
        if (layer >= h->layers) { /* all outside: the last one instead */
            view->layerOffset = (uint16_t)(h->layers - 1);
            view->layerCount = 1;
            cut = true;
        } else if (layers > h->layers - layer) {
            view->layerCount = (uint16_t)(h->layers - layer);
            cut = true;
        }
    }
    if ((v->set & NVN_VIEW_LEVELS) && h->levels && level >= h->levels) {
        view->mipLevelOffset = (uint8_t)(h->levels - 1);
        view->mipLevelCount = 1;
        cut = true;
    }
    if (cut) {
        LOG_SOME(16, O2N_ERR,
                 "NVN: texture %u (%ux%u, format 0x%x, target %u, pool %u) has %u layers and %u "
                 "levels, and the game registers a view of layers %u+%u and levels from %u on: "
                 "cut to what the image has, as deko3d checks nothing",
                 slot, h->width, h->height, h->format, h->target, h->pool, h->layers, h->levels,
                 layer, layers, level);
    }
}

/* Takes the image's first n levels, which hold no data (tex_skip), out of the
   view. If it has no others, it shows the first with data. */
static void view_skip(DkImageView *view, uint32_t n)
{
    const uint32_t from = view->mipLevelOffset, count = view->mipLevelCount;
    if (from >= n) {
        return;
    }
    view->mipLevelOffset = (uint8_t)n;
    if (count) { /* 0: up to the last one, as before */
        view->mipLevelCount = from + count > n ? (uint8_t)(from + count - n) : 1;
    }
}

/* deko3d writes the image's size in the image's own texels, wrong for a view
   whose format has another block size (BC7 blocks written as RGBA32_Uint).
   True: *d was corrected. */
static bool desc_fix_size(const NvnTex *t, uint32_t seen_as, DkImageDescriptor *d)
{
    const O2nNvnFormat *const own = seen_as ? o2n_nvn_format(t->format) : NULL;
    uint32_t words[DESC_SIZE / 4];
    if (!own) {
        return false;
    }
    o2n_memcpy(words, d, sizeof(words));
    if (!o2n_nvn_tic_view_dims(words, own->image, seen_as)) {
        return false;
    }
    o2n_memcpy(d, words, sizeof(words));
    return true;
}

/* The descriptor for `view`, which o2n_nvn_view made of t and v, without the
   first skip levels. */
static void desc_make(const NvnTex *t, const NvnView *v, DkImageView *view, bool image,
                      uint32_t skip, DkImageDescriptor *d)
{
    const NvnTexHost *const h = nvn_tex_host(t->slot);
    view_keep_inside(t->slot, v, view);
    if (h && skip < h->levels) {
        view_skip(view, skip);
    }
    dkImageDescriptorInitialize(d, view, image, false);
    if (desc_fix_size(t, (uint32_t)view->format, d)) {
        ONCE("NVN: texture %u (format 0x%x) is %s of format 0x%x to the shaders, whose blocks "
             "have another size; the descriptor counts that format's texels",
             t->slot, t->format, image ? "an image" : "a texture",
             v && (v->set & NVN_VIEW_FORMAT) ? v->format : 0);
    }
}

/* Held where a descriptor and its table entry are written, and where
   tex_skip checks and replaces one: a texture registered in between would
   get the other's descriptor. */
static O2nSpin g_desc_lock = O2N_SPIN_INIT;

/* The descriptor in the game's memory at `at`, for all that is known of it from
   its table entry e, if it is that of texture t with `was` levels skipped: made
   anew with skip. The table knows ids, not pools: only an equal descriptor is
   t's. The caller has g_desc_lock. */
static bool desc_replace(uint8_t *at, const NvnRegEntry *e, const NvnTex *t, uint32_t was,
                         uint32_t skip)
{
    DkImageView view;
    DkImageDescriptor d;
    if (!o2n_nvn_view(t->slot, &e->view, &view)) {
        return false;
    }
    desc_make(t, &e->view, &view, false, was, &d);
    if (o2n_memcmp(at, &d, sizeof(d)) || !o2n_nvn_view(t->slot, &e->view, &view)) {
        return false;
    }
    desc_make(t, &e->view, &view, false, skip, &d);
    o2n_memcpy(at, &d, sizeof(d));
    return true;
}

/* Makes the descriptors anew that pool tp has of t, of `was` levels skipped. */
static void pool_skip(const NvnDescPool *tp, const NvnTex *t, uint32_t was, uint32_t skip)
{
    for (uint32_t id = 0; id < NVN_REG_IDS && (int)id < tp->n; id++) {
        const uint32_t page =
            __atomic_load_n(&g_nvn_reg_tex_dir[id / NVN_REG_PAGE], __ATOMIC_ACQUIRE);
        if (!page) { /* no texture in that range */
            id |= NVN_REG_PAGE - 1;
            continue;
        }
        const NvnRegEntry *const e = reg_in_page(false, page, id);
        uint8_t *const at = desc_at(tp, (int)id);
        if (!at || __atomic_load_n(&e->slot, __ATOMIC_ACQUIRE) != t->slot) {
            continue;
        }
        o2n_spin_lock(&g_desc_lock);
        const bool written = __atomic_load_n(&e->slot, __ATOMIC_ACQUIRE) == t->slot &&
                             desc_replace(at, e, t, was, skip);
        o2n_spin_unlock(&g_desc_lock);
        if (written) {
            desc_flush(tp, (int)id, 1);
        }
    }
}

/* The first n levels of t get no data (t2t_put): it is drawn from level n
   on, like a texture loaded with fewer levels. This goes for descriptors
   from now on (NvnTexHost.skip) and for the ones there already. */
static void tex_skip(const NvnTex *t, uint32_t n)
{
    NvnTexHost *const h = nvn_tex_host(t->slot);
    const uint32_t skip = n > t->cut ? n - t->cut : 0; /* the image has none of the cut ones */
    const uint32_t was = h && skip ? __atomic_load_n(&h->skip, __ATOMIC_ACQUIRE) : skip;
    if (skip <= was) {
        return;
    }
    __atomic_store_n(&h->skip, (uint8_t)skip, __ATOMIC_RELEASE);
    static uint32_t lines;
    if (__atomic_fetch_add(&lines, 1, __ATOMIC_RELAXED) < 4) {
        O2N_INFO("NVN: the game fills texture %u (%dx%d format 0x%x, %d levels) by copies of "
                 "smaller block-compressed textures; they go to the levels of their size, and "
                 "sampling starts at level %u",
                 t->slot, t->width, t->height, t->format, t->levels, skip);
    }
    for (NvnDescPool **p = g_tex_pools; p < g_tex_pools + TEX_POOLS; p++) {
        const NvnDescPool *const tp = __atomic_load_n(p, __ATOMIC_ACQUIRE);
        if (tp && tp->magic == NVN_DPOOL_MAGIC) {
            pool_skip(tp, t, was, skip);
        }
    }
}

/* The id at `at`, whose table entry is e, has no texture from now on: it gets
   the placeholder. True: written; else there is none, and the game's memory
   stays as it is. */
static bool register_none(uint8_t *at, NvnRegEntry *e)
{
    const bool written = g_nvn_dummy.ok;
    o2n_spin_lock(&g_desc_lock);
    if (written) {
        o2n_memcpy(at, &g_nvn_dummy.texture, DESC_SIZE);
    }
    if (e) {
        __atomic_store_n(&e->slot, 0, __ATOMIC_RELEASE);
    }
    o2n_spin_unlock(&g_desc_lock);
    return written;
}

/* The same id gets t as v shows it, which is *view so far. */
static void register_view(uint8_t *at, NvnRegEntry *e, const NvnTex *t, const NvnView *v,
                          DkImageView *view, bool image)
{
    const NvnTexHost *const h = nvn_tex_host(t->slot);
    DkImageDescriptor d;
    o2n_spin_lock(&g_desc_lock);
    const uint32_t skip = h && !image ? __atomic_load_n(&h->skip, __ATOMIC_ACQUIRE) : 0;
    desc_make(t, v, view, image, skip, &d);
    o2n_memcpy(at, &d, sizeof(d));
    if (e) {
        e->view = v ? *v : (NvnView){0};
        __atomic_store_n(&e->slot, t->slot, __ATOMIC_RELEASE);
    }
    o2n_spin_unlock(&g_desc_lock);
}

static void register_tex(const NvnDescPool *tp, int id, const NvnTex *t, const NvnView *v,
                         bool image)
{
    uint8_t *const at = desc_at(tp, id);
    const bool made = t && t->magic == NVN_TEX_MAGIC;
    if (!at || !made) {
        ONCE("NVN: a texture is registered at %d, which its pool does not have, or was never "
             "initialized",
             id);
        return;
    }
    NvnRegEntry *const e = reg_entry(image, (uint32_t)id);
    DkImageView view;
    const bool shown = o2n_nvn_view(t->slot, v, &view);
    if (shown) {
        register_view(at, e, t, v, &view, image);
    } else {
        ONCE("NVN: format 0x%x gave texture %u no image: shaders that sample it see one white "
             "texel",
             t->format, t->slot);
    }
    if (shown || register_none(at, e)) {
        desc_flush(tp, id, 1);
    }
    if (shown && t->has_layout) {
        watch_registered(t->slot);
    }
}

/* 1 once the game registered an image (one a shader can write). */
volatile uint32_t g_nvn_first_image;

static void nvnTexturePoolRegisterImage(const NvnDescPool *pool, int id, const NvnTex *tex,
                                        const NvnView *view)
{
    FIRST("nvnTexturePoolRegisterImage");
    if (g_nvn_first_image == 0) {
        __atomic_store_n(&g_nvn_first_image, 1, __ATOMIC_RELEASE);
        o2n_nvn_rx_first_image();
    }
    register_tex(pool, id, tex, view, true);
}

static void nvnTexturePoolRegisterTexture(const NvnDescPool *pool, int id, const NvnTex *tex,
                                          const NvnView *view)
{
    FIRST("nvnTexturePoolRegisterTexture");
    register_tex(pool, id, tex, view, false);
}

static bool nvnSamplerPoolInitialize(NvnDescPool *sp, const NvnPool *pool, int64_t start,
                                     int count)
{
    FIRST("nvnSamplerPoolInitialize");
    desc_pool_init(sp, pool, start, count, &g_nvn_dummy.sampler);
    return true;
}

static void register_sampler(const NvnDescPool *sp, int id, const NvnSamplerParams *p)
{
    uint8_t *at = desc_at(sp, id);
    if (!at) {
        ONCE("NVN: a sampler is registered at %d, which its pool does not have", id);
        return;
    }
    DkSamplerDescriptor d;
    NvnCall c = {.op = NC_SAMPLER_DESC, .p = {p}, .out = {&d}};
    if (!rpc(&c)) {
        o2n_memcpy(at, &d, sizeof(d));
        desc_flush(sp, id, 1);
    }
}

/* The same for a sampler and for a builder no sampler was made of. */
static void nvnSamplerPoolRegisterSamplerBuilder(const NvnDescPool *pool, int id,
                                                 const NvnSamplerBuilder *from)
{
    FIRST("nvnSamplerPoolRegisterSamplerBuilder");
    register_sampler(pool, id, &from->p);
}

static void nvnSamplerPoolRegisterSampler(const NvnDescPool *pool, int id, const NvnSampler *from)
{
    FIRST("nvnSamplerPoolRegisterSampler");
    register_sampler(pool, id, &from->p);
}

/* --- samplers ------------------------------------------------------------------------------------------- */

SETTER(nvnSamplerBuilderSetDevice, NvnSamplerBuilder, void *, dev)
SETTER(nvnSamplerBuilderSetLodBias, NvnSamplerBuilder, float, p.lod_bias)
SETTER(nvnSamplerBuilderSetMaxAnisotropy, NvnSamplerBuilder, float, p.aniso)

static void nvnSamplerBuilderSetReductionFilter(NvnSamplerBuilder *b, int r)
{
    b->p.reduction = (uint8_t)r;
}

static void nvnSamplerBuilderSetMinMagFilter(NvnSamplerBuilder *b, int min, int mag)
{
    b->p.min_filter = (uint8_t)min;
    b->p.mag_filter = (uint8_t)mag;
}

static void nvnSamplerBuilderSetWrapMode(NvnSamplerBuilder *b, int s, int t, int r)
{
    NvnSamplerParams *p = &b->p;
    p->wrap_r = (uint8_t)r;
    p->wrap_t = (uint8_t)t;
    p->wrap_s = (uint8_t)s;
}

static void nvnSamplerBuilderSetLodClamp(NvnSamplerBuilder *b, float min, float max)
{
    b->p.lod_min = min;
    b->p.lod_max = max;
}

static void nvnSamplerBuilderSetCompare(NvnSamplerBuilder *b, int mode, int func)
{
    b->p.compare_mode = (uint8_t)mode;
    b->p.compare_func = (uint8_t)func;
}

static void nvnSamplerBuilderSetBorderColor(NvnSamplerBuilder *b, const float *c)
{
    o2n_memcpy(b->p.border, c, sizeof(b->p.border));
}

static bool nvnSamplerInitialize(NvnSampler *s, const NvnSamplerBuilder *b)
{
    FIRST("nvnSamplerInitialize");
    *s = (NvnSampler){.magic = NVN_SAMPLER_MAGIC, .p = b->p};
    return true;
}

static void nvnSamplerFinalize(NvnSampler *s)
{
    s->magic = 0;
}

/* --- shader keys -----------------------------------------------------------------------------------------
 *
 * The runtime runs its own translation of each shader and finds it by a key:
 * the first 8 bytes of SHA-256 over the first CTL_HEAD bytes of the shader's
 * control section (bytes 0x30..0x33 taken as zero) and its code.
 *
 * Control section, what is read of it (NVN2's magic and version at +0, +4):
 * a variant ID at +0x20..0x2F, where in the code area the shader's own
 * constants start (c1) at +0x40, the size of the code area at +0x44. */
#define CTL_HEAD 0x48u
#define CTL_MAGIC 0x98761234u
#define CTL_VERSION 0xC9u

/* Keys already worked out, by the code's GPU address and its control
   section. Not only for speed: the console never runs the game's code, so the
   memory of keyed code may be given back (NC_SHADER_SEEN), and then the key
   can only come from here. So only shaders that got a place here are reported
   to the service thread. */
#define KEYS_BITS 16
#define KEYS_MAX (1u << KEYS_BITS)
#define KEYS_PROBES 32u
enum { KEY_FREE = 0, KEY_SET = 1, KEY_AHEAD = 2 /* by code_pool_prekey, not set by the game yet */ };
typedef struct {
    uint64_t data;    /* GPU address of the code */
    uint64_t control; /* CtlHash.all */
    uint64_t key;
    uint64_t cpu;     /* the code's CPU address if its memory may be given back, else 0 */
    uint64_t family;  /* CtlHash.family */
    uint32_t ncode, state;
} KeyEntry;
static KeyEntry g_keys[KEYS_MAX];
static O2nSpin g_keys_lock = O2N_SPIN_INIT;
static uint32_t g_keys_used, g_keys_full; /* entries; inserts that found no place */

void o2n_nvn_shader_cache_stats(uint32_t *used, uint32_t *full)
{
    *used = COUNTED(g_keys_used);
    *full = COUNTED(g_keys_full);
}

/* A control section as the table and the key take it. */
typedef struct {
    uint8_t head[CTL_HEAD]; /* its first bytes, as they are hashed for the key */
    uint64_t all;           /* a hash of them */
    uint64_t family;        /* the same without the variant ID: an archive's variants of
                               a shader share its code and differ only there */
} CtlHash;

static uint64_t fnv1a(const uint8_t *p, size_t n)
{
    uint64_t h = 0xcbf29ce484222325ull;
    while (n--) {
        h = (h ^ *p++) * 0x100000001b3ull;
    }
    return h;
}

static void ctl_hash(CtlHash *h, const uint8_t *ctl)
{
    uint8_t anonymous[CTL_HEAD];
    o2n_memcpy(h->head, ctl, CTL_HEAD);
    o2n_memset(h->head + 0x30, 0, 4);
    o2n_memcpy(anonymous, h->head, CTL_HEAD);
    o2n_memset(anonymous + 0x20, 0, 0x10);
    h->all = fnv1a(h->head, CTL_HEAD);
    h->family = fnv1a(anonymous, CTL_HEAD);
}

static uint64_t shader_sha(const CtlHash *h, const uint8_t *code, uint32_t ncode)
{
    O2nSha256 sha;
    uint8_t digest[32];
    o2n_sha256_init(&sha);
    o2n_sha256_update(&sha, h->head, CTL_HEAD);
    o2n_sha256_update(&sha, code, ncode);
    o2n_sha256_final(&sha, digest);
    uint64_t key = 0;
    for (int i = 0; i < 8; i++) {
        key = key << 8 | digest[i];
    }
    return key;
}

/* The entry of a shader, or the free one where it would go (KEY_FREE); NULL
   if there is neither within KEYS_PROBES. Lock held. */
static KeyEntry *key_place(uint64_t data, uint32_t ncode, uint64_t control)
{
    uint32_t at = (uint32_t)(((data ^ control ^ ncode) * 0x9e3779b97f4a7c15ull) >> 40);
    for (uint32_t n = 0; n < KEYS_PROBES; n++) {
        KeyEntry *e = &g_keys[(at + n) % KEYS_MAX];
        if (!e->state || (e->data == data && e->ncode == ncode && e->control == control)) {
            return e;
        }
    }
    return NULL;
}

/* Takes a shader's key from the table. *first (may be NULL): the key was
   worked out ahead, and this is the game's first use of it. */
static bool key_get(uint64_t data, uint32_t ncode, uint64_t control, uint64_t *key, bool *first)
{
    o2n_spin_lock(&g_keys_lock);
    KeyEntry *e = key_place(data, ncode, control);
    bool found = e && e->state;
    if (found) {
        *key = e->key;
        if (first && e->state == KEY_AHEAD) {
            e->state = KEY_SET;
            *first = true;
        }
    }
    o2n_spin_unlock(&g_keys_lock);
    return found;
}

/* Puts a shader's key in the table; false if it has no place there. An entry
   that is there is written over, but by KEY_AHEAD left alone. */
static bool key_put(uint64_t data, uint32_t ncode, const CtlHash *ctl, uint64_t key, uint64_t cpu,
                    uint32_t state)
{
    o2n_spin_lock(&g_keys_lock);
    KeyEntry *e = key_place(data, ncode, ctl->all);
    if (!e) {
        g_keys_full++;
    } else if (!e->state || state != KEY_AHEAD) {
        g_keys_used += !e->state;
        *e = (KeyEntry){.data = data,
                        .control = ctl->all,
                        .key = key,
                        .cpu = cpu,
                        .family = ctl->family,
                        .ncode = ncode,
                        .state = state};
    }
    o2n_spin_unlock(&g_keys_lock);
    return e != NULL;
}

/* The key of code whose memory was given back, by its CPU address: a pool
   made again over the same memory gives it a new GPU address, and a variant
   has another control section. Nothing has written there since, so an entry
   for that place and family is of this very code. Looks through the whole
   table, but this is rare. */
static bool key_by_memory(uint64_t cpu, uint32_t ncode, uint64_t family, uint64_t *key)
{
    const KeyEntry *same = NULL;
    o2n_spin_lock(&g_keys_lock);
    for (const KeyEntry *e = g_keys; !same && e < &g_keys[KEYS_MAX]; e++) {
        if (e->cpu == cpu && e->state && e->family == family && e->ncode == ncode) {
            same = e;
        }
    }
    if (same) {
        *key = same->key;
    }
    o2n_spin_unlock(&g_keys_lock);
    return same != NULL;
}

/* --- keys for a whole shader file ahead of time --------------------------------------------
 *
 * Code goes back to the system where whole chunks of a pool are keyed, but
 * a game sets only a few of the shaders in its files, so most chunks would
 * never be. Often a code pool is exactly the code section of one BNSH file.
 * So the first shader keyed in a pool makes this look for that file: the
 * nearest BNSH header before the shader's control section, on a page start
 * (files are loaded 4 KiB aligned). If the file indeed lists that shader, all
 * its others whose code is in the pool are keyed too and handed to the
 * service thread, which keeps their constants and gives the code back. In
 * any other case nothing happens. */
#define BNSH_MAGIC 0x48534E42ull /* "BNSH\0\0\0\0" */
#define BNSH_GRSC 0x63737267u    /* "grsc", its first block, at +0x60 */
#define BNSH_BACK 0x1000000u     /* how far back a header is looked for */
#define BNSH_STAGES 6u

static bool fits(uint64_t off, uint64_t n, uint64_t size)
{
    return off <= size && n <= size - off;
}

/* Whether some chunk of [at, stop) counts as mapped. */
static bool any_chunk_mapped(const O2nCommit *c, uint64_t at, uint64_t stop)
{
    const uint64_t chunk = 1ull << c->shift;
    while (at < stop && !o2n_commit_mapped(c, at)) {
        at = (at | (chunk - 1)) + 1;
    }
    return at < stop;
}

/* Whether [a, a + n) can be read: it is readable, or lazy memory that a read
   would map. A chunk that counts as mapped may still not be, if it is
   another pool's that the CPU may not touch. */
static bool lazy_readable(const O2nCommit *c, uint64_t a, uint64_t n)
{
    const uint64_t end = a + n;
    uint64_t at = a & ~0xFFFull;
    while (at < end) {
        MemoryInfo m;
        u32 page;
        if (!o2n_commit_inside(c, at) || R_FAILED(svcQueryMemory(&m, &page, at))) {
            return false;
        }
        const uint64_t next = m.addr + m.size, stop = next < end ? next : end;
        const bool readable = m.perm & Perm_R;
        if (next <= at || (!readable && any_chunk_mapped(c, at, stop))) {
            return false;
        }
        at = next;
    }
    return true;
}

/* A BNSH file in memory, and where a walk over its stage records is. */
typedef struct {
    const uint8_t *file;
    uint64_t at, size;
    uint64_t variants; /* offset of its table of nvariant */
    uint32_t nvariant;
    uint64_t pool, pool_size; /* the code pool's CPU memory */
    uint32_t variant, stage;  /* the next record */
    uint32_t skipped;         /* records that make no sense */
} BnshWalk;

/* One of them. */
typedef struct {
    const uint8_t *ctl;
    uint64_t code; /* CPU address, in the pool or in the file */
    uint32_t ncode;
    bool in_file;
} BnshStage;

/* A pointer in the file as an offset into it: it is stored as one, and is an
   address once the game has relocated the file. ~0: it points elsewhere. */
static uint64_t bnsh_off(const BnshWalk *w, uint64_t field)
{
    uint64_t v = o2n_rd64(w->file + field);
    return v < w->size ? v : v - w->at < w->size ? v - w->at : ~0ull;
}

static bool bnsh_stage(const BnshWalk *w, uint64_t rec, BnshStage *s)
{
    uint64_t ctl = bnsh_off(w, rec + 8), raw = o2n_rd64(w->file + rec + 0x10);
    if (!fits(ctl, CTL_HEAD, w->size)) {
        return false;
    }
    uint64_t off = bnsh_off(w, rec + 0x10);
    s->ctl = w->file + ctl;
    s->ncode = o2n_rd32(w->file + rec + 0x18);
    s->code = raw - w->pool < w->pool_size ? raw : off != ~0ull ? w->at + off : 0;
    s->in_file = s->code && fits(s->code - w->at, s->ncode, w->size);
    return s->code && s->ncode &&
           (s->in_file || fits(s->code - w->pool, s->ncode, w->pool_size)) &&
           o2n_rd32(s->ctl) == CTL_MAGIC && o2n_rd32(s->ctl + 4) == CTL_VERSION &&
           o2n_rd32(s->ctl + 0x44) == s->ncode;
}

/* The next valid stage record; false at the end. */
static bool bnsh_next(BnshWalk *w, BnshStage *s)
{
    for (; w->variant < w->nvariant; w->variant++, w->stage = 0) {
        uint64_t prog = bnsh_off(w, w->variants + 0x40ull * w->variant + 0x10);
        if (!prog || !fits(prog, 0x38, w->size)) {
            continue;
        }
        while (w->stage < BNSH_STAGES) {
            uint64_t rec = bnsh_off(w, prog + 8 + 8 * w->stage++);
            if (!rec || !fits(rec, 0x20, w->size)) {
                continue; /* the program has no such stage */
            }
            if (bnsh_stage(w, rec, s)) {
                return true;
            }
            w->skipped++;
        }
    }
    return false;
}

/* Finds the file with the control section at ctl. The result: NULL, and *w is
   ready to walk; or why not. *header: the header found, whatever is wrong
   with it. */
static const char *bnsh_find(const O2nCommit *c, uint64_t ctl, BnshWalk *w, uint64_t *header)
{
    uint64_t lo = 0, hi = 0; /* the mapping looked up last */
    bool readable = false;
    for (uint64_t at = ctl & ~0xFFFull; ctl - at <= BNSH_BACK && o2n_commit_inside(c, at);
         at -= 0x1000) {
        if (!o2n_commit_mapped(c, at)) {
            continue;
        }
        if (at < lo || at >= hi) {
            MemoryInfo mi;
            u32 page;
            if (R_FAILED(svcQueryMemory(&mi, &page, at))) {
                break;
            }
            lo = mi.addr;
            hi = mi.addr + mi.size;
            readable = mi.perm & Perm_R;
        }
        const uint8_t *p = (const uint8_t *)(uintptr_t)at;
        if (!readable || o2n_rd64(p) != BNSH_MAGIC || o2n_rd32(p + 0x60) != BNSH_GRSC) {
            continue;
        }
        *header = at;
        w->file = p;
        w->at = at;
        w->size = o2n_rd32(p + 0x1C);
        if (w->size <= ctl + CTL_HEAD - at || w->size >= (1ull << 31) ||
            !lazy_readable(c, at, w->size)) {
            return "its first control section lies outside the BNSH header in front of it";
        }
        w->nvariant = o2n_rd32(p + 0x7C);
        w->variants = bnsh_off(w, 0x80);
        if (w->nvariant > (1u << 20) || !fits(w->variants, 0x40ull * w->nvariant, w->size)) {
            return "the variation table in its BNSH file makes no sense";
        }
        return NULL;
    }
    return "nothing in front of its first control section is a BNSH header";
}

/* The shader code pool, with a GPU address, around CPU address a: its slot,
   0 if there is none. */
static uint32_t code_pool_at(uint64_t a)
{
    uint32_t top = nvn_pools_top();
    for (uint32_t slot = 1; slot <= top; slot++) {
        const NvnPoolHost *h = &g_nvn.pools[slot - 1];
        if (h->used && h->cpu && (h->flags & NVN_POOL_SHADER_CODE) && pool_whole(h) &&
            a - (uint64_t)(uintptr_t)h->cpu < h->size) {
            return slot;
        }
    }
    return 0;
}

/* Shaders on their way to the service thread: a few at a time, as game
   threads have no heap. */
typedef struct {
    NvnPrekey e[64];
    uint32_t n, slot;
    uint64_t given; /* bytes of code given back for them */
} PrekeyBatch;

static void prekey_send(PrekeyBatch *b)
{
    if (b->n) {
        NvnCall c = {.op = NC_SHADER_POOL, .a = {b->n, b->slot}, .p = {b->e}};
        rpc(&c);
        b->given += c.a[2];
        b->n = 0;
    }
}

typedef enum { PREKEY_DONE, PREKEY_HAD, PREKEY_NO } Prekeyed;

/* Keys one stage of the file whose code is at cpu in pool h. copied: the pool
   holds a copy of the file's code, which must be the same. */
static Prekeyed prekey_stage(PrekeyBatch *b, const NvnPoolHost *h, const BnshStage *s,
                             uint64_t cpu, bool copied)
{
    const uint64_t off = cpu - (uint64_t)(uintptr_t)h->cpu;
    if (!fits(off, s->ncode, h->size) || (copied && !s->in_file)) {
        return PREKEY_NO;
    }
    CtlHash ctl;
    uint64_t key;
    ctl_hash(&ctl, s->ctl);
    if (key_get(h->gpu + off, s->ncode, ctl.all, &key, NULL)) {
        return PREKEY_HAD;
    }
    const uint8_t *code = (const uint8_t *)(uintptr_t)cpu;
    if (o2n_nvn_code_gone(cpu, s->ncode)) {
        /* A variant of one keyed before. */
        if (!key_by_memory(cpu, s->ncode, ctl.family, &key)) {
            return PREKEY_NO;
        }
    } else {
        if (copied && o2n_memcmp(code, (const void *)(uintptr_t)s->code, s->ncode)) {
            return PREKEY_NO;
        }
        key = shader_sha(&ctl, code, s->ncode);
    }
    if (!key_put(h->gpu + off, s->ncode, &ctl, key, cpu, KEY_AHEAD)) {
        return PREKEY_NO; /* the table is full: its code has to stay */
    }
    uint32_t c1 = o2n_rd32(s->ctl + 0x40);
    b->e[b->n++] = (NvnPrekey){cpu, s->ncode, c1 < s->ncode ? c1 : s->ncode, key};
    if (b->n == sizeof(b->e) / sizeof(b->e[0])) {
        prekey_send(b);
    }
    return PREKEY_DONE;
}

/* A shader with its code at cpu and its control section at ctl was keyed: if
   it is the first in its pool, keys the rest of its file. */
static void code_pool_prekey(uint64_t cpu, const uint8_t *ctl)
{
    static uint32_t found_files, missed_files;
    uint32_t slot = code_pool_at(cpu);
    NvnPoolHost *h = pool_at(slot);
    if (!h || __atomic_exchange_n(&h->prekeyed, 1, __ATOMIC_ACQ_REL)) {
        return;
    }
    const O2nCommit *c = &g_o2n_commit;
    const uint64_t at = (uint64_t)(uintptr_t)ctl;
    const uint64_t pool = (uint64_t)(uintptr_t)h->cpu;
    BnshWalk start = {.pool = pool, .pool_size = h->size};
    BnshStage s;
    uint64_t header = 0;
    uint32_t seen = 0;

    /* First the record of this very shader: without it the file is not known
       to be the pool's. It also tells where the code is in the pool: the
       records either point there, or into the file, of whose code the pool
       has a copy, `moved` bytes on. */
    const char *why = bnsh_find(c, at, &start, &header);
    bool ours = false;
    for (BnshWalk w = start; !why && !ours && bnsh_next(&w, &s); seen++) {
        ours = s.ctl == ctl;
    }
    if (!ours) {
        uint32_t n = __atomic_fetch_add(&missed_files, 1, __ATOMIC_RELAXED);
        if (n < 8 || (n & (n - 1)) == 0) {
            O2N_INFO("NVN: shader pool %u (%lu KiB at 0x%lx) not keyed ahead: %s (control "
                     "section at 0x%lx, %s lazy memory; header at 0x%lx; %u stage records); its "
                     "code goes back shader by shader (%u such pools)",
                     slot, (unsigned long)(h->size >> 10), (unsigned long)pool,
                     why ? why : "its BNSH file has the first shader in none of its stage records",
                     (unsigned long)at, o2n_commit_inside(c, at) ? "in" : "outside",
                     (unsigned long)header, seen, n + 1);
        }
        return;
    }

    const uint64_t moved = cpu - s.code;
    PrekeyBatch b;
    b.n = 0;
    b.slot = slot;
    b.given = 0;
    uint32_t keyed = 0, not_keyed = 0;
    BnshWalk w = start;
    while (bnsh_next(&w, &s)) {
        Prekeyed r = prekey_stage(&b, h, &s, s.code + moved, moved != 0);
        keyed += r == PREKEY_DONE;
        not_keyed += r == PREKEY_NO;
    }
    prekey_send(&b);
    not_keyed += w.skipped;
    const uint32_t files = __atomic_add_fetch(&found_files, 1, __ATOMIC_RELAXED);
    if (files <= 8 || ((files - 1) & (files - 2)) == 0) {
        O2N_INFO("NVN: shader code pool %u (%lu KiB) has a BNSH file (%s): %u of its shaders keyed "
                 "ahead, %u not, %lu KiB of code given back; %u such pools so far",
                 slot, (unsigned long)(h->size >> 10),
                 moved ? "with a copy of its code" : "in place", keyed, not_keyed,
                 (unsigned long)(b.given >> 10), files);
    }
}

/* --- programs ---------------------------------------------------------------------------------- */

/* The code of a shader the game sets, as its control section tells. */
typedef struct {
    const uint8_t *code; /* where the CPU sees it */
    uint32_t bytes;
    uint32_t consts; /* where its own constants begin, `bytes` if it has none */
} ShaderCode;

/* False: this is no shader the runtime can use. */
static bool shader_code(const NvnShaderData *sd, ShaderCode *s)
{
    const uint8_t *const section = sd->control;
    if (!section) {
        return false;
    }
    const uint32_t magic = o2n_rd32(section), version = o2n_rd32(section + 4);
    if (magic != CTL_MAGIC || version != CTL_VERSION) {
        ONCE("NVN: this is no shader control section of NVN2 (magic 0x%x, version 0x%x)", magic,
             version);
        return false;
    }
    s->bytes = o2n_rd32(section + 0x44);
    s->consts = o2n_rd32(section + 0x40);
    s->consts = s->consts < s->bytes ? s->consts : s->bytes;
    const bool sane = s->bytes && s->bytes < 1u << 24;
    s->code = sane ? o2n_nvn_gpu_to_cpu(sd->data, s->bytes) : NULL;
    return s->code != NULL;
}

/* A shader whose code the runtime gave back, set at an address it has no key
   for: it may be a variant of one keyed before. */
static bool shader_key_gone(const NvnShaderData *sd, const ShaderCode *s, const CtlHash *h,
                            uint64_t *key)
{
    const uint64_t cpu = (uint64_t)(uintptr_t)s->code;
    if (key_by_memory(cpu, s->bytes, h->family, key)) {
        key_put(sd->data, s->bytes, h, *key, cpu, KEY_SET);
        return true;
    }
    LOG_SOME(8, O2N_ERR,
             "NVN: a shader is set whose code (0x%lx, 0x%x bytes) the runtime gave back, "
             "and its key is lost: what it draws is missing",
             (unsigned long)cpu, s->bytes);
    return false;
}

/* The service thread gets to know a shader that is set for the first time. With
   its code: it copies the constants, and may then give the code's memory back
   (may_go). NULL: it has them, and the code is gone already; what is left is to
   fetch its translation. */
static void shader_seen_call(const ShaderCode *s, uint64_t key, bool may_go)
{
    NvnCall c = {.op = NC_SHADER_SEEN, .a = {[3] = key, [4] = may_go}};
    if (s) {
        c.a[0] = (uint64_t)(uintptr_t)s->code;
        c.a[1] = s->bytes;
        c.a[2] = s->consts;
    }
    rpc(&c);
}

/* The key of a shader the game sets. *c1, *c1n: where the CPU finds its own
   constants, the end of the code area; 0 if it has none. False: it has no
   key, and what it would draw is left out. */
static bool shader_key(const NvnShaderData *sd, uint64_t *key, uint64_t *c1, uint32_t *c1n)
{
    ShaderCode s;
    const bool usable = shader_code(sd, &s);
    const uint64_t cpu = usable ? (uint64_t)(uintptr_t)s.code : 0;
    *c1n = usable ? s.bytes - s.consts : 0;
    *c1 = *c1n ? cpu + s.consts : 0;
    if (!usable) {
        return false;
    }

    CtlHash h;
    bool first = false;
    ctl_hash(&h, sd->control);
    if (key_get(sd->data, s.bytes, h.all, key, &first)) {
        if (first) {
            shader_seen_call(NULL, *key, false);
        }
        return true;
    }
    if (o2n_nvn_code_gone(cpu, s.bytes)) {
        return shader_key_gone(sd, &s, &h, key);
    }
    *key = shader_sha(&h, s.code, s.bytes);
    const bool may_go = o2n_nvn_may_drop(cpu);
    if (!key_put(sd->data, s.bytes, &h, *key, may_go ? cpu : 0, KEY_SET)) {
        return true;
    }
    shader_seen_call(&s, *key, may_go);
    if (may_go) {
        code_pool_prekey(cpu, sd->control);
    }
    return true;
}

static bool nvnProgramInitialize(NvnProg *p, void *d)
{
    (void)d;
    FIRST("nvnProgramInitialize");
    *p = (NvnProg){.magic = NVN_PROG_MAGIC};
    return true;
}

/* Block b of the program table, NULL if there can be none. The service thread
   has a heap and makes a block that is missing; g_nvn.lock is held, but open
   during that call, so two threads may ask for the same one. */
static NvnProgHost *prog_block(uint32_t b)
{
    if (!g_nvn.prog[b]) {
        o2n_spin_unlock(&g_nvn.lock);
        NvnCall make = {.op = NC_PROG_BLOCK, .a = {b}};
        rpc(&make);
        o2n_spin_lock(&g_nvn.lock);
    }
    return g_nvn.prog[b];
}

/* Claims a cleared record of the program table; 0: all taken. */
static uint32_t take_prog_slot(void)
{
    uint32_t slot = 0;
    o2n_spin_lock(&g_nvn.lock);
    for (uint32_t first = 1; first <= NVN_PROG_BLOCKS * NVN_PROG_BLOCK; first += NVN_PROG_BLOCK) {
        NvnProgHost *const block = prog_block(first / NVN_PROG_BLOCK);
        uint32_t i = 0;
        while (block && i < NVN_PROG_BLOCK && block[i].used) {
            i++;
        }
        if (!block) {
            break;
        }
        if (i < NVN_PROG_BLOCK) {
            o2n_memset(&block[i], 0, sizeof(block[i]));
            block[i].used = 1;
            slot = first + i;
            break;
        }
    }
    o2n_spin_unlock(&g_nvn.lock);
    return slot;
}

static void free_prog(NvnProg *p)
{
    if (p->slot) {
        NvnCall c = {.op = NC_PROG_FREE, .a = {p->slot, 0}};
        rpc(&c);
        p->slot = 0;
    }
}

/* Stage `stage` of a program got no key. The code address tells the pool it
   is in, if it is a made-up one. */
static void unkeyed_log(uint32_t slot, int stage, const NvnShaderData *sd)
{
    static uint32_t count;
    const uint32_t n = __atomic_add_fetch(&count, 1, __ATOMIC_RELAXED);
    if (!log_due(n, 8)) {
        return;
    }
    const uint64_t code = sd->data;
    const char *where = "not made up; pools in use";
    uint32_t pools; /* the number that `where` ends with */
    if (code - NVN_SHADER_POOL_LO < NVN_SHADER_POOL_HI - NVN_SHADER_POOL_LO) {
        where = "made up, shader code pool";
        pools = (uint32_t)((code - (1ull << 40)) >> 32);
    } else {
        pools = nvn_pools_top();
    }
    O2N_ERR("NVN: no key for shader %d of program %u (this is number %u): code address 0x%lx (%s "
            "%u), control %s; nothing is drawn with it",
            stage, slot, n, (unsigned long)code, where, pools, sd->control ? "given" : "missing");
}

/* Puts n stages into the program: each gets the key its translation is found
   by. The service thread reads them at the draw. */
static bool nvnProgramSetShaders(NvnProg *p, int n, const NvnShaderData *stages)
{
    FIRST("nvnProgramSetShaders");
    const uint32_t count = (uint32_t)n;
    if (count > NVN_STAGES) {
        O2N_ERR("NVN: a program of %d stages; there are %u", n, NVN_STAGES);
        return false;
    }
    free_prog(p);
    const uint32_t slot = take_prog_slot();
    if (slot == 0) {
        ONCE("NVN: no free slot for another program; what it draws is missing");
        return false;
    }

    NvnProgHost *host = nvn_prog_host(slot);
    host->n = count;
    for (uint32_t s = 0; s < count; s++) {
        const bool found = shader_key(&stages[s], &host->key[s], &host->c1[s], &host->c1n[s]);
        host->keyed[s] = found;
        if (!found) {
            unkeyed_log(slot, (int)s, &stages[s]);
        }
    }
    p->nstage = count;
    p->slot = slot;
    p->magic = NVN_PROG_MAGIC;

    if (COUNT(g_nvn.programs, 1) <= 4) {
        const uint64_t key = count && host->keyed[0] ? host->key[0] : 0;
        O2N_INFO("NVN: program %u has %d stage(s), the first with key %016lx", slot, n,
                 (unsigned long)key);
    }
    return true;
}

static void nvnProgramFinalize(NvnProg *p)
{
    free_prog(p);
    p->magic = 0; /* as every finalized object */
}

/* --- windows ------------------------------------------------------------------------------------- */

static void nvnWindowBuilderSetDefaults(NvnWinBuilder *b)
{
    FIRST("nvnWindowBuilderSetDefaults");
    BUILDER_RESET(b);
    b->interval = 1;
}
SETTER(nvnWindowBuilderSetDevice, NvnWinBuilder, void *, dev)
SETTER(nvnWindowBuilderSetNativeWindow, NvnWinBuilder, void *, native)
SETTER(nvnWindowBuilderSetPresentInterval, NvnWinBuilder, int, interval)

static void nvnWindowBuilderSetTextures(NvnWinBuilder *b, int n, const NvnTex *const *list)
{
    const int most = NVN_WINDOW_TEXTURES;
    if (n > most) {
        O2N_ERR("NVN: the game gives a window %d textures; it gets the first %d", n, most);
    }
    b->ntex = n > most ? most : n;
    for (int i = b->ntex - 1; i >= 0; i--) {
        b->tex[i] = list[i];
    }
}

/* The record of a new window. It has the number of each texture, 0 for one the
   game never initialized. */
static void win_host_start(NvnWinHost *h, const NvnWinBuilder *b)
{
    h->interval = b->interval;
    h->ntex = b->ntex;
    h->next = 0; /* the texture the first acquire takes */
    o2n_memset(h->crop, 0, sizeof(h->crop)); /* no crop: all of the texture */
    for (int i = 0; i < NVN_WINDOW_TEXTURES; i++) {
        __atomic_store_n(&h->present_seq[i], 0u, __ATOMIC_RELEASE);
    }
    for (int i = 0; i < b->ntex && i < NVN_WINDOW_TEXTURES; i++) {
        const NvnTex *t = b->tex[i];
        h->tex[i] = t && t->magic == NVN_TEX_MAGIC ? t->slot : 0;
    }
}

static bool nvnWindowInitialize(NvnWin *w, const NvnWinBuilder *b)
{
    FIRST("nvnWindowInitialize");
    *w = (NvnWin){0}; /* what the game finds after a failure */
    ensure_device();
    NvnWinHost *const hosts = g_nvn.wins;
    const uint32_t slot = take_slot(&hosts->used, sizeof(*hosts), NVN_MAX_WINDOWS);
    if (!slot) {
        O2N_ERR("NVN: the game makes more than %u windows", NVN_MAX_WINDOWS);
        return false;
    }
    win_host_start(&hosts[slot - 1], b);
    if (rpc(&(NvnCall){.op = NC_WIN_INIT, .a = {slot}, .p = {b->native}})) {
        hosts[slot - 1].used = 0;
        return false;
    }
    const bool fewer = b->nactive > 0 && b->nactive < b->ntex;
    *w = (NvnWin){.magic = NVN_WIN_MAGIC, .slot = slot, .native = b->native,
                  .interval = b->interval, .ntex = b->ntex,
                  .nactive = fewer ? b->nactive : b->ntex};
    return true;
}

/* The runtime's record of a window, NULL if w is not one. */
static NvnWinHost *win_host(const NvnWin *w)
{
    return w->magic == NVN_WIN_MAGIC ? &g_nvn.wins[w->slot - 1] : NULL;
}

static void nvnWindowFinalize(NvnWin *w)
{
    FIRST("nvnWindowFinalize");
    if (win_host(w)) {
        NvnCall c = {.op = NC_WIN_FINI, .a = {w->slot}};
        rpc(&c);
        w->magic = 0;
    }
}

/* gpu_present_wait = game: the present that has to run before texture i of
   the window is the game's again, 0: it is already. The console's window
   gives a texture back when the display shows the next one, which is when
   the present after the texture's own runs: a present waits for a free
   swapchain image, so this holds a game that is ahead of the display, not
   one that the GPU holds up. But never later than present_room would let the
   game go on, or it would wait there instead, in the middle of its frame.
   And never for a present that is not queued yet: that could be forever. */
static uint32_t acquire_wait_at(const NvnWinHost *h, int i)
{
    const NvnPost *q = &g_nvn_post;
    const bool by_game = g_nvn_present_game && i >= 0 && i < (int)NVN_WINDOW_TEXTURES;
    if (!by_game || !__atomic_load_n(&q->on, __ATOMIC_ACQUIRE)) {
        return 0;
    }
    const uint32_t newest = __atomic_load_n(&q->presents_posted, __ATOMIC_ACQUIRE);
    const uint32_t own = __atomic_load_n(&h->present_seq[i], __ATOMIC_ACQUIRE);
    /* Counted back from the newest one, as the numbers wrap: the furthest
       that present_room allows, or less if the texture's next is later. */
    const uint32_t most = NVN_POST_PRESENTS_AHEAD - 1u;
    uint32_t back = most;
    if (own != 0) {
        const int32_t later = (int32_t)(own + 1u - (newest - most)); /* than the furthest */
        back = later <= 0 ? most : (uint32_t)later >= most ? 0 : most - (uint32_t)later;
    }
    const uint32_t need = newest - back;
    const bool to_come = (int32_t)(__atomic_load_n(&q->presents_run, __ATOMIC_ACQUIRE) - need) < 0;
    return to_come ? need : 0;
}

/* The window's textures take turns: all, or the first nactive of them
   (nvnWindowSetNumActiveTextures). Which one it is now. */
static int window_turn(const NvnWin *w, NvnWinHost *h)
{
    const bool fewer = w->nactive > 0 && w->nactive < h->ntex;
    const int turns = fewer ? w->nactive : h->ntex;
    const int now = h->next >= turns ? 0 : h->next;
    h->next = now + 1 >= turns ? 0 : now + 1;
    return now;
}

/* The sync that comes with a window texture. Signalled if the texture is free
   (present 0), else it will be once that present has run. */
static void window_sync(NvnSyncHost *sync, uint32_t present)
{
    if (!present) {
        __atomic_store_n(&sync->state, 2, __ATOMIC_RELEASE);
        return;
    }
    __atomic_store_n(&sync->present_at, present, __ATOMIC_RELAXED);
    __atomic_store_n(&sync->state, 3, __ATOMIC_RELEASE);
    /* What this thread posts from now on waits for that present too (post). */
    __atomic_store_n(&g_acq_need, present, __ATOMIC_RELEASE);
    __atomic_store_n(&g_acq_tls, tls_self(), __ATOMIC_RELEASE);
}

/* A window texture is free at once, as the replay copies it to a swapchain
   image in queue order, before anything later can draw into it. Only with
   gpu_present_wait = game may its sync wait for a present (acquire_wait_at):
   the game then waits for the display where it would on the console, and may
   choose its frame rate by how long that takes. Later work can run before
   such a present (nvn_dk.c, pending presents), so waits for the sync by
   queues and command buffers wait for that present too (NC_QUEUE_WAIT,
   nvnCommandBufferWaitSync). */
static int nvnWindowAcquireTexture(NvnWin *w, NvnSync *s, int *idx)
{
    NvnWinHost *h = win_host(w);
    if (!h || !idx) {
        return NVN_WINDOW_ACQUIRE_ERROR;
    }
    const int turn = *idx = window_turn(w, h);
    const uint32_t slot = sync_slot(s);
    ft_ev(FT_ACQUIRE, slot, 0);
    if (slot) {
        window_sync(&g_nvn.syncs[slot - 1], acquire_wait_at(h, turn));
    }
    return NVN_WINDOW_ACQUIRE_SUCCESS;
}

GETTER(nvnWindowGetPresentInterval, NvnWin, int, o->interval)

/* The game changes its frame rate: writes what it had seen in its last
   frames (NvnFeedStat.pair_bins), newest first. */
static void interval_log(int now, int was)
{
    static uint32_t lines;
    if (__atomic_fetch_add(&lines, 1, __ATOMIC_RELAXED) >= 48) {
        return;
    }
    char text[200] = "none";
    size_t len = 0;
    uint32_t last = g_ctl_n, n = last < 8 ? last : 8;
    for (uint32_t i = 1; i <= n && len < sizeof(text); i++) {
        uint64_t work = armTicksToNs(g_ctl_t[(last - i) % 8]) / 100000u; /* 0.1 ms */
        uint64_t wait = armTicksToNs(g_ctl_w[(last - i) % 8]) / 100000u;
        len += (size_t)o2n_snprintf(text + len, sizeof(text) - len, "%s%lu.%lu/%lu.%lu",
                                    i > 1 ? " " : "", (unsigned long)(work / 10),
                                    (unsigned long)(work % 10), (unsigned long)(wait / 10),
                                    (unsigned long)(wait % 10));
    }
    O2N_INFO("NVN: present interval %d instead of %d, set by the game; the frames before, newest "
             "first (ms of its own work after the window texture wait, up to the end of the GPU "
             "wait / ms of that window texture wait): %s",
             now, was, text);
}

static void nvnWindowSetPresentInterval(NvnWin *w, int v)
{
    if (v != w->interval && w->interval > 0) {
        interval_log(v, w->interval);
    }
    w->interval = v;
    NvnWinHost *h = win_host(w);
    if (h) {
        h->interval = v;
    }
}

static void nvnWindowSetCrop(NvnWin *w, int x, int y, int width, int height)
{
    /* With the caller: a patch of the render size begins there. */
    LOG_SOME(4, O2N_INFO, "NVN: nvnWindowSetCrop(%d, %d, %dx%d) called from 0x%lx", x, y, width,
             height, (unsigned long)(uintptr_t)__builtin_return_address(0));
    NvnWinHost *h = win_host(w);
    const int32_t crop[4] = {x, y, width, height};
    o2n_memcpy(w->crop, crop, sizeof(crop));
    if (h) {
        o2n_memcpy(h->crop, crop, sizeof(crop));
    }
}

/* --- the present gate (o2n/pgate.h) ---------------------------------------------------------------
 *
 * A game.ini can name an instruction (present_gate) that its game runs at the
 * start of each frame, on the thread that presents, with a register that says
 * whether the frame will be shown. o2n_nvn_present_gate decides that: one in
 * k is. k comes from the service thread, which times the shown frames
 * (nvn_dk.c). What the gate's thread submits in the other frames carries
 * NVN_SUBMIT_UNSHOWN, and the replay leaves out its drawing (unshown_drops). */
NvnGate g_nvn_gate = {.k = 1, .k_max = O2N_PGATE_KMAX};
static bool g_pg_on;               /* there is a gate (both from the boot) */
static uint64_t g_pg_thread;       /* the gate's thread (TLS address), 0: no frame yet */
static O2nPgateFrames g_pg_frames; /* belongs to that thread */
static uint64_t g_pg_show_t0;      /* its CPU ticks at the start of the shown frame it is in, or 0 */
static uint32_t g_pg_skip;         /* it is in a frame that is not shown */
static uint32_t g_pg_group;        /* how many frames the next present stands for */
static uint32_t g_pg_seen;         /* some frame began here since the last present */

void o2n_nvn_pgate_setup(uint32_t fps_limit, uint32_t k_max, const uint64_t *keep, uint32_t n)
{
    /* The frame rates the game asks for that are left to it: what fits. */
    uint32_t kept = 0;
    while (kept < n && kept < O2N_PGATE_KEEP_MAX) {
        g_nvn_gate.keep[kept] = keep[kept];
        kept++;
    }
    g_nvn_gate.nkeep = kept;
    const uint32_t most = o2n_pgate_k_max(k_max);
    g_nvn_gate.k_max = most;
    g_pg_on = true;
    __atomic_store_n(&g_nvn_gate.k, o2n_pgate_k_min(fps_limit, most), __ATOMIC_RELEASE);
}

/* For the status line: groups that waited for the GPU, frames shown because
   the group was full. */
void nvn_pgate_cycle(uint64_t *waited, uint64_t *forced)
{
    *waited = COUNTED(g_pg_frames.waited);
    *forced = COUNTED(g_pg_frames.forced);
}

bool nvn_pgate_on(void)
{
    return g_pg_on;
}

/* The frames a present stands for. Only the first present after a gated
   frame gets them: one from a loading screen or menu that does not run the
   gate stands for none. */
uint32_t nvn_pgate_group(void)
{
    return g_pg_on ? __atomic_exchange_n(&g_pg_group, 0u, __ATOMIC_ACQ_REL) : 0;
}

/* Whether the calling thread is the gate's. */
static bool pgate_mine(void)
{
    return g_pg_on && tls_self() == __atomic_load_n(&g_pg_thread, __ATOMIC_ACQUIRE);
}

/* The frame the calling thread is in (gpu_sync_ahead): 0 not the gate's
   thread, 1 a shown one or none yet, 2 one that is not shown. */
static uint32_t pgate_frame(void)
{
    return !pgate_mine() ? 0 : __atomic_load_n(&g_pg_skip, __ATOMIC_ACQUIRE) ? 2 : 1;
}

static uint64_t pgate_submit_flags(void)
{
    return pgate_frame() == 2 ? NVN_SUBMIT_UNSHOWN : 0;
}

/* The calling thread's own CPU time in ticks. */
static bool thread_ticks(uint64_t *ticks)
{
    return R_SUCCEEDED(
        svcGetInfo(ticks, InfoType_ThreadTickCount, CUR_THREAD_HANDLE, UINT64_MAX));
}

static bool steps_shows_next(void);

/* The calling thread is the gate's from now on. */
static void gate_thread_note(void)
{
    static uint32_t changes;
    const uint64_t me = tls_self(), was = __atomic_load_n(&g_pg_thread, __ATOMIC_ACQUIRE);
    if (was == me) {
        return;
    }
    __atomic_store_n(&g_pg_thread, me, __ATOMIC_RELEASE);
    if (changes++ < 4) {
        O2N_INFO("NVN: present gate: %s thread begins frame %lu (k %u)", was ? "another" : "its",
                 (unsigned long)g_pg_frames.frames + 1, COUNTED(g_nvn_gate.k));
    }
}

/* Whether the frame that begins is shown, by the gate's own count. own_choice:
   the game would show it. */
static bool gate_shows(bool own_choice)
{
    __atomic_store_n(&g_pg_seen, 1u, __ATOMIC_RELEASE);
    const uint32_t k = __atomic_load_n(&g_nvn_gate.k, __ATOMIC_ACQUIRE);
    if (!o2n_pgate_frame(&g_pg_frames, k, own_choice)) {
        return false;
    }
    __atomic_store_n(&g_pg_group, g_pg_frames.last_group, __ATOMIC_RELEASE);
    return true;
}

/* The hook. *reg: the byte with the game's own choice, replaced by ours. */
void o2n_nvn_present_gate(uint64_t *reg)
{
    gate_thread_note();
    /* The last frame may have been one of several steps (below). Those are all
       shown, and so is the one after, whether it is another of them or the
       game has left play: that one is paced by the fps limit. It ends no
       group. */
    const bool after_steps = steps_shows_next();
    if (after_steps) {
        o2n_pgate_restart(&g_pg_frames);
    }
    const bool show = after_steps || gate_shows((uint8_t)*reg);
    *reg = (*reg & ~0xFFull) | show;
    if (show && !thread_ticks(&g_pg_show_t0)) { /* up to its present: present_show_cpu */
        g_pg_show_t0 = 0;
    }
    __atomic_store_n(&g_pg_skip, !show, __ATOMIC_RELEASE);
    ft_gate(show, after_steps);
}

/* --- frames of several steps (o2n/pgate.h) ---
------------------------------------------------------------
 *
 * Another way to save GPU time: the profile's code runs the game's step
 * several times in one frame. The frame_steps instruction, at the start of
 * such a frame on the presenting thread, asks here how many, and the time
 * since the last such frame gives the answer. The present that ends the frame
 * is held on the display for as many refreshes as fps_limit asks for, instead
 * of a sleep (nvnQueuePresentTexture).
 *
 * A game can have both this (in play) and a present gate (in its menus). The
 * gate shows the frame that begins after one of several steps. If the gate
 * did start a frame as not shown, submits of it have been left out already,
 * so it must stay hidden: the answer is 0, one step, and the gate is asked
 * again.
 *
 * Only the time between two such frames in a row counts. After a frame of
 * another kind (the code said one step, O2N_STEPS_ASK_ONE, or there was more
 * than one present since the last time) it starts again with the fewest. */
static bool g_fs_on;           /* game.ini has a frame_steps line */
static O2nSteps g_fs;          /* of the hook's thread; nvn_steps_counts reads it */
static uint64_t g_fs_last;     /* tick the last such frame began at, 0: the next is the first */
static uint32_t g_fs_cur;      /* steps of the frame in progress, 0: another kind */
static uint32_t g_fs_frame;    /* the same for the next present to take */
static uint32_t g_fs_next;     /* for the gate: show the next frame */
static uint32_t g_fs_presents; /* since the hook ran last */

/* Why frames had one step, for the frame pacing report: the place the
   profile's code gave (32 bits with O2N_STEPS_ASK_ONE; in 16 slots, filled by
   the hook's thread only), none given, no slot left; and frames the gate had
   begun as not shown. */
#define FS_PLACES 16u
static struct {
    uint32_t place[FS_PLACES], count[FS_PLACES];
    uint32_t none, other, hidden;
} g_fs_one;

static void steps_place_note(uint32_t place)
{
    uint32_t *count = place ? &g_fs_one.other : &g_fs_one.none;
    for (uint32_t i = 0; place && i < FS_PLACES; i++) {
        uint32_t have = __atomic_load_n(&g_fs_one.place[i], __ATOMIC_ACQUIRE);
        if (!have) {
            __atomic_store_n(&g_fs_one.place[i], place, __ATOMIC_RELEASE);
        }
        if (!have || have == place) {
            count = &g_fs_one.count[i];
            break;
        }
    }
    COUNT(*count, 1u);
}

static uint32_t take_count(uint32_t *count)
{
    return __atomic_exchange_n(count, 0u, __ATOMIC_RELAXED);
}

/* The counts since the last call, at most max places. */
uint32_t nvn_steps_where_take(uint32_t *where, uint32_t *n, uint32_t max, uint32_t *none,
                              uint32_t *other, uint32_t *skipped)
{
    uint32_t used = 0;
    for (uint32_t i = 0; i < FS_PLACES; i++) {
        uint32_t place = __atomic_load_n(&g_fs_one.place[i], __ATOMIC_ACQUIRE);
        uint32_t count = place ? take_count(&g_fs_one.count[i]) : 0;
        if (count && used < max) {
            where[used] = place;
            n[used] = count;
            used++;
        }
    }
    *none = take_count(&g_fs_one.none);
    *other = take_count(&g_fs_one.other);
    *skipped = take_count(&g_fs_one.hidden);
    return used;
}

static bool steps_shows_next(void)
{
    return g_fs_on && __atomic_exchange_n(&g_fs_next, 0u, __ATOMIC_ACQ_REL);
}

void o2n_nvn_frame_steps_setup(uint32_t fps_limit, uint32_t k_most)
{
    o2n_steps_init(&g_fs, fps_limit, k_most);
    g_fs_on = true;
}

/* A frame of several steps begins: how many it gets. presents: since the
   last such frame. */
static uint32_t steps_several(uint32_t presents)
{
    const uint64_t now = armGetSystemTick(), before = g_fs_last;
    g_fs_last = now ? now : 1; /* 0 has a meaning of its own, here and in us */
    uint64_t us = 0;
    if (before && presents < 2) {
        us = armTicksToNs(now - before) / 1000u;
        us = us ? us : 1;
    }
    const uint32_t steps = o2n_steps_next(&g_fs, us);
    ft_ev(FT_STEPS, steps, us > UINT32_MAX ? UINT32_MAX : (uint32_t)us);
    return steps;
}

/* What the frame that begins gets: its number of steps, or 0 if it is of
   another kind. one: the profile's code wants one step, at `place`. */
static uint32_t steps_begin(bool one, uint32_t place)
{
    const uint32_t presents = __atomic_exchange_n(&g_fs_presents, 0u, __ATOMIC_ACQ_REL);
    if (one) {
        steps_place_note(place);
    } else if (__atomic_load_n(&g_pg_skip, __ATOMIC_ACQUIRE)) {
        COUNT(g_fs_one.hidden, 1u); /* the gate has begun it as not shown */
    } else {
        const uint32_t steps = steps_several(presents);
        __atomic_store_n(&g_fs_frame, steps, __ATOMIC_RELEASE);
        __atomic_store_n(&g_fs_cur, steps, __ATOMIC_RELEASE);
        __atomic_store_n(&g_fs_next, 1u, __ATOMIC_RELEASE);
        __atomic_store_n(&g_pg_seen, 1u, __ATOMIC_RELEASE); /* no sleep in present_limit */
        return steps;
    }
    __atomic_store_n(&g_fs_cur, 0u, __ATOMIC_RELEASE);
    g_fs_last = 0; /* the row ends here */
    return 0;
}

/* The hook. *reg: the question in its high half, with O2N_STEPS_ASK_ONE a
   place in the low one; the answer. */
void o2n_nvn_frame_steps(uint64_t *reg)
{
    const uint32_t ask = (uint32_t)(*reg >> 32), place = (uint32_t)*reg;
    if (ask == O2N_STEPS_ASK_NOW) { /* from any thread: what is the frame now? */
        *reg = __atomic_load_n(&g_fs_cur, __ATOMIC_ACQUIRE);
    } else {
        *reg = g_fs_on ? steps_begin(ask == O2N_STEPS_ASK_ONE, place) : 1;
    }
}

/* For the status line: frames by their number of steps, breaks in the row, and
   the limits in use. */
void nvn_steps_counts(uint64_t by_k[O2N_PGATE_KMAX + 1], uint64_t *gaps, uint32_t *k_min,
                      uint32_t *k_max)
{
    for (uint32_t k = 0; k <= O2N_PGATE_KMAX; k++) {
        by_k[k] = COUNTED(g_fs.by_k[k]);
    }
    *gaps = COUNTED(g_fs.gaps);
    *k_min = g_fs.k_min;
    *k_max = g_fs.k_max;
}

bool nvn_steps_on(void)
{
    return g_fs_on;
}

/* The steps of the frame a present ends, for the first present after it. */
static uint32_t steps_take(void)
{
    return g_fs_on ? __atomic_exchange_n(&g_fs_frame, 0u, __ATOMIC_ACQ_REL) : 0;
}

/* --- the GPU time a game sees (game.ini scene_gpu_time) -------------------------------------
 *
 * A game with a resolution controller of its own reads the last frame's GPU
 * time from its timestamps. With dynamic resolution this hook, where it has
 * that number in a register, replaces it by the runtime's, which the service
 * thread works out for each shown frame it has timed (nvn_dk.c sgt_note).
 * With a present gate the game's own would alternate, as hidden frames have
 * only copies and compute.
 *
 * The runtime's number is some presents old (the frame pacing reads
 * timestamps FP_LAG presents later). A controller that acts after a few heavy
 * frames would then act on the same frames again and again, down to its
 * lowest size. So if the line describes when it acts, this keeps the same
 * count as the controller (o2n_sgt_step), and once it must have acted, gives
 * it a harmless number until frames made after that are timed. Light frames
 * are held only after the first heavy ones, since before that the scene is
 * at full size. All on the game's frame thread. */
#define SGT_REFRESH_NS 16666667ull
NvnGpuTime g_nvn_gpu_time = {.aim = 100};
/* The line's hold, times in ns. ns 0: none. */
static struct {
    uint64_t over, under, ns;
    uint32_t over_n, under_n;
} g_sgt_line;
static O2nSgtCount g_sgt_count;
static uint64_t g_sgt_hold_to; /* hold until a frame from this present on is timed */

void o2n_nvn_scene_gpu_time_setup(uint32_t fps_limit, uint32_t aim, const O2nSceneGpuHold *hold)
{
    g_nvn_gpu_time.aim = aim >= 50 && aim <= 100 ? aim : 100;
    if (hold && hold->over_n && hold->under_n) { /* times in 1/1000 of a refresh */
        g_sgt_line.over = SGT_REFRESH_NS * hold->over / 1000u;
        g_sgt_line.under = SGT_REFRESH_NS * hold->under / 1000u;
        g_sgt_line.ns = SGT_REFRESH_NS * hold->hold / 1000u;
        g_sgt_line.over_n = hold->over_n;
        g_sgt_line.under_n = hold->under_n;
    }
    __atomic_store_n(&g_nvn_gpu_time.fps, fps_limit, __ATOMIC_RELEASE); /* on, with the line set */
}

/* The hook. *reg: the GPU time the game measured, replaced by the presenter's
   once that has one. */
void o2n_nvn_scene_gpu_time(uint64_t *reg)
{
    const bool on = __atomic_load_n(&g_nvn_gpu_time.fps, __ATOMIC_ACQUIRE) != 0;
    const uint64_t of = on ? __atomic_load_n(&g_nvn_gpu_time.of, __ATOMIC_ACQUIRE) : 0;
    uint64_t ns = on ? __atomic_load_n(&g_nvn_gpu_time.ns, __ATOMIC_ACQUIRE) : 0;
    if (ns == 0) {
        return;
    }
    COUNT(g_nvn_gpu_time.reads, 1);
    const bool line = g_sgt_line.ns != 0;
    if (line && of < g_sgt_hold_to) {
        ns = g_sgt_line.ns;
    }
    *reg = ns;
    if (!line) {
        return;
    }
    int acts = o2n_sgt_step(&g_sgt_count, ns, g_sgt_line.over, g_sgt_line.under,
                            g_sgt_line.over_n, g_sgt_line.under_n);
    if (acts >= 0) {
        /* The frame in the making may still have the old size: so from the
           present after the next one. */
        g_sgt_hold_to = __atomic_load_n(&g_nvn_gpu_time.next, __ATOMIC_ACQUIRE) + 1;
        COUNT(g_nvn_gpu_time.holds[acts], 1);
    }
}

/* --- a scene size that changes while playing (game.ini scene_size live) ------------------------
 *
 * For a game without a resolution controller the runtime is the controller
 * (o2n/livesize.h). The profile's code reads the size for each frame from
 * g_nvn_live.size: width in the low half, height in the high, in one word so
 * that no read gets half a change. It starts as the render size; with dynamic
 * resolution the presenting game thread steps it at each present, by the
 * same GPU time figure as above. */
static O2nLiveSize g_live;
NvnLive g_nvn_live;

/* Where the profile's code finds the size. */
uint64_t o2n_nvn_live_addr(void)
{
    return (uint64_t)(uintptr_t)&g_nvn_live.size;
}

/* Render size, floor (used if dynamic) and step. */
void o2n_nvn_live_setup(uint32_t rw, uint32_t rh, uint32_t fw, uint32_t fh, uint32_t sw,
                        uint32_t sh, bool dynamic)
{
    if (!dynamic) {
        fw = rw;
        fh = rh;
    }
    o2n_live_init(&g_live, rw, rh, fw, fh, sw, sh);
    __atomic_store_n(&g_nvn_live.size, o2n_live_size(&g_live), __ATOMIC_RELEASE);
    __atomic_store_n(&g_nvn_live.on, g_live.steps != 0, __ATOMIC_RELEASE);
}

/* At each present: one step if the GPU time says so. */
static void live_step(void)
{
    const bool moves = __atomic_load_n(&g_nvn_live.on, __ATOMIC_ACQUIRE) != 0;
    if (!moves) {
        return;
    }
    const uint64_t of = __atomic_load_n(&g_nvn_gpu_time.of, __ATOMIC_ACQUIRE);
    const uint64_t ns = __atomic_load_n(&g_nvn_gpu_time.ns, __ATOMIC_ACQUIRE);
    /* A change now is for the frame after this present. Before that one's
       present come those that are queued and this one, all of the old
       size. */
    const uint64_t first =
        __atomic_load_n(&g_nvn_gpu_time.next, __ATOMIC_ACQUIRE) + NVN_POST_PRESENTS_AHEAD + 2u;
    uint32_t was = g_live.at;
    if (!o2n_live_note(&g_live, ns, SGT_REFRESH_NS, of, first)) {
        return;
    }
    uint64_t size = o2n_live_size(&g_live);
    __atomic_store_n(&g_nvn_live.size, size, __ATOMIC_RELEASE);
    const bool down = g_live.at > was;
    uint64_t n = COUNT(g_nvn_live.moves[!down], 1);
    if (log_due(n, 8)) {
        O2N_INFO("NVN: the live scene size goes %s to %ux%u (time %u): the GPU took %lu.%lu ms "
                 "for a frame, counted for a display of 60 Hz",
                 down ? "down" : "up", (unsigned)(uint32_t)size, (unsigned)(size >> 32),
                 (unsigned)n, (unsigned long)(ns / 1000000), (unsigned long)(ns / 100000 % 10));
    }
}

/* --- frame trace (diagnostics) -------------------------------------------------------------------
 *
 * With diagnostics on: every queue and sync call of the game with its time,
 * over six frames of the present gate (FT_ROUNDS times in a run) and over six
 * frames of several steps (FT_STEP_ROUNDS times). This shows what a sync wait
 * stands between, that is, what it protects (gpu_sync_ahead ends some of them
 * early). Begun and ended recordings and flushed ranges come too often: only
 * their number between two other calls is kept. The service thread adds when
 * it was done with each submit and when each present got its image, since a
 * present that waits for one holds up the submits behind it. */
#define FT_EVENTS 512u
#define FT_ROUNDS 4u
#define FT_STEP_ROUNDS 2u
#define FT_GATES 7u /* gate calls in a round: six frames, and the start of the next */

/* Counts of the calls that are not kept one by one: by other threads [0] and
   by the gate's [1]. */
typedef uint32_t FtCounts[FT_COUNTED][2];

typedef struct {
    uint64_t tick, tls;
    uint32_t kind, a, b;
    FtCounts counted;           /* before this call and after the one before */
    uint64_t counted_from, counted_to; /* the ticks of the first and last of them */
} FtEvent;
static FtEvent g_ft[FT_EVENTS];
static uint32_t g_ft_n; /* calls so far, more than FT_EVENTS if the table was full */
static uint32_t g_ft_on;
static FtCounts g_ft_counted;
static uint64_t g_ft_from, g_ft_to;

/* Rounds: only the gate's thread uses these. A round begins after so many
   frames of its kind. */
static const uint32_t k_ft_at[FT_ROUNDS] = {3000, 5000, 8000, 12000};
static const uint32_t k_ft_steps_at[FT_STEP_ROUNDS] = {1500, 4000};
static uint32_t g_ft_rounds, g_ft_step_rounds; /* done */
static uint32_t g_ft_step_frames;              /* frames of several steps so far */
static uint32_t g_ft_gates;                    /* gate calls in this round */
static bool g_ft_steps;                        /* this round is of those */

static bool ft_running(void)
{
    return __atomic_load_n(&g_ft_on, __ATOMIC_ACQUIRE) != 0;
}

/* Counts a call for the next event, and widens the time its counts span. */
static void ft_count(uint32_t kind)
{
    if (ft_running()) {
        const uint64_t now = armGetSystemTick();
        uint64_t unset = 0;
        __atomic_compare_exchange_n(&g_ft_from, &unset, now, false, __ATOMIC_ACQ_REL,
                                    __ATOMIC_ACQUIRE);
        __atomic_store_n(&g_ft_to, now, __ATOMIC_RELEASE);
        COUNT(g_ft_counted[kind][pgate_mine()], 1);
    }
}

/* One event of the trace, with what was only counted since the last one. */
static void ft_ev(uint32_t kind, uint32_t a, uint32_t b)
{
    if (!ft_running()) {
        return;
    }
    const uint32_t at = __atomic_fetch_add(&g_ft_n, 1, __ATOMIC_ACQ_REL);
    FtEvent *const e = at < FT_EVENTS ? &g_ft[at] : NULL;
    if (e == NULL) {
        return; /* full until it is printed */
    }
    e->tick = armGetSystemTick();
    e->tls = tls_self();
    e->kind = kind;
    e->a = a;
    e->b = b;
    e->counted_from = __atomic_exchange_n(&g_ft_from, 0, __ATOMIC_ACQ_REL);
    e->counted_to = __atomic_load_n(&g_ft_to, __ATOMIC_ACQUIRE);
    for (uint32_t k = 0; k < FT_COUNTED * 2; k++) {
        e->counted[k / 2][k % 2] =
            __atomic_exchange_n(&g_ft_counted[k / 2][k % 2], 0, __ATOMIC_ACQ_REL);
    }
}

/* Two arguments for "%u.%03u ms", from microseconds; and for "%lu.%03lu ms",
   the time of a tick from the round's start (a counted call of another thread
   can be a little before it). */
#define FT_MS(us) (us) / 1000u, (us) % 1000u
#define FT_AT(tick) FT_MS(ft_us(t0, (tick)))

static unsigned long ft_us(uint64_t t0, uint64_t tick)
{
    return tick > t0 ? (unsigned long)(armTicksToNs(tick - t0) / 1000u) : 0;
}

/* A line about event e of the round that began at t0. */
#define FT_LINE(text, ...)                                                                         \
    O2N_INFO("frame trace: +%lu.%03lu ms " text, FT_AT(e->tick), ##__VA_ARGS__)

static void ft_print_counted(const FtEvent *e, uint64_t t0)
{
    uint32_t all[FT_COUNTED], any = 0;
    for (uint32_t k = 0; k < FT_COUNTED; k++) {
        all[k] = e->counted[k][0] + e->counted[k][1];
        any |= e->counted[k][0] | e->counted[k][1];
    }
    if (any) {
        O2N_INFO("frame trace:   from +%lu.%03lu to +%lu.%03lu ms: %u recordings began (%u by the "
                 "gate's thread) and %u ended (%u); %u mapped ranges were flushed (%u)",
                 FT_AT(e->counted_from ? e->counted_from : e->counted_to), FT_AT(e->counted_to),
                 all[FT_REC_BEGIN], e->counted[FT_REC_BEGIN][1], all[FT_REC_END],
                 e->counted[FT_REC_END][1], all[FT_FLUSH], e->counted[FT_FLUSH][1]);
    }
}

/* The events of the service thread. */
static void ft_print_service(const FtEvent *e, uint64_t t0)
{
    const uint32_t a = e->a, b = e->b;
    /* NVN_FT_NUS: a count above 24 bits of microseconds. */
    const uint32_t an = a >> 24, aus = a & 0xFFFFFFu, bn = b >> 24, bus = b & 0xFFFFFFu;
    switch (e->kind) {
    case FT_SV_FRAME:
        FT_LINE("service thread: GPU time of the frame presented %u.%03u ms ago: %u.%03u ms",
                FT_MS(b), FT_MS(a));
        break;
    case FT_SV_LOAD:
        FT_LINE("service thread: in it, %u shader(s) loaded: %u.%03u ms, of which the shader "
                "pack's file took %u.%03u ms",
                an, FT_MS(aus), FT_MS(b));
        break;
    case FT_SV_GPU:
        FT_LINE("service thread: in it, %u hand-over(s) to the GPU: %u.%03u ms, and %u new GPU "
                "block(s): %u.%03u ms",
                an, FT_MS(aus), bn, FT_MS(bus));
        break;
    case FT_SV_CPU:
        FT_LINE("service thread: in it, CPU time %u.%03u ms, waits for free command memory "
                "%u.%03u ms",
                FT_MS(a), FT_MS(b));
        break;
    case FT_SV_REPLAY:
        FT_LINE("service thread: a submit of %u list(s) replayed in %u.%03u ms", a, FT_MS(b));
        break;
    case FT_SV_ACQUIRE:
        FT_LINE("service thread: swapchain image %u for a present, after a wait of %u.%03u ms", b,
                FT_MS(a));
        break;
    default:
        break;
    }
}

/* who: a mark for calls of other threads than the gate's, or "". */
static void ft_print_event(const FtEvent *e, uint64_t t0, const char *who)
{
    static const char *const k_wait_end[] = {
        [NVN_SYNC_ALREADY_SIGNALED] = "already signalled",
        [NVN_SYNC_CONDITION_SATISFIED] = "signalled",
        [NVN_SYNC_TIMEOUT_EXPIRED] = "timed out",
        [NVN_SYNC_FAILED] = "failed",
    };
    const uint32_t a = e->a, b = e->b;
    switch (e->kind) {
    case FT_GATE: /* a: shown; b: the frame's number */
        FT_LINE("gate: frame %u %s%s", b,
                g_ft_steps ? "starts, to make more than one step"
                : a        ? "is shown"
                           : "is not shown",
                who);
        break;
    case FT_STEPS: /* a: how many; b: us since the frame before began */
        FT_LINE("frame of %u step(s), begun %u.%03u ms after the one before it%s", a, FT_MS(b),
                who);
        break;
    case FT_FENCE:
        FT_LINE("fence for sync %u%s%s", a, b ? " (in a shown frame)" : "", who);
        break;
    case FT_WAIT: { /* b: ms << 16 | fences queued << 8 | flags */
        const uint32_t ms = b >> 16, queued = b >> 8 & 0xFF;
        FT_LINE("sync %u is waited for, %u ms at most; a %s fenced it last, and %u of its fences "
                "are queued but not run%s%s",
                a, ms, b & 2 ? "shown frame" : "frame not shown or another thread", queued,
                b & 1 ? "; a wait of a frame not shown" : "", who);
        break;
    }
    case FT_WAITED: /* a: the wait's result; b: us it took */
        FT_LINE("end of that wait: %s, %u.%03u ms after it began%s", k_wait_end[a & 3], FT_MS(b),
                who);
        break;
    case FT_QWAIT:
        FT_LINE("the queue waits for sync %u%s", a, who);
        break;
    case FT_SUBMIT:
        FT_LINE("submit of %u list(s)%s%s", a,
                b & NVN_SUBMIT_UNSHOWN ? ", frame not shown" : "", who);
        break;
    case FT_ACQUIRE:
        FT_LINE("the game has its window texture (sync %u)%s", a, who);
        break;
    case FT_PRESENT:
        FT_LINE("present%s", who);
        break;
    case FT_FINISH:
        FT_LINE("queue finish%s", who);
        break;
    default:
        ft_print_service(e, t0);
        break;
    }
}

/* Prints the round that has just ended. */
static void ft_print(void)
{
    const uint32_t calls = g_ft_n;
    const bool full = calls >= FT_EVENTS;
    const FtEvent *const end = &g_ft[full ? FT_EVENTS : calls];
    if (!calls) {
        return;
    }
    const uint64_t t0 = g_ft[0].tick, gate = __atomic_load_n(&g_pg_thread, __ATOMIC_ACQUIRE);
    O2N_INFO("frame trace %u: %u calls, the first in %s %u%s (ms count from there; a mark shows "
             "calls by other threads)",
             1 + g_ft_rounds + g_ft_step_rounds, (uint32_t)(end - g_ft),
             g_ft_steps ? "the frame of several steps" : "the gate's frame", g_ft[0].b,
             full ? "; the table was full" : "");
    for (const FtEvent *e = g_ft; e < end; e++) {
        ft_print_counted(e, t0);
        ft_print_event(e, t0, e->tls != gate ? " (another thread)" : "");
    }
}

/* Whether a round is due that starts at this frame; *of_steps: of frames of
   several steps. A round of the gate's frames starts at one that is not
   shown, so that it holds whole pairs; one of the others at a frame after
   such a frame (they are all shown). */
static bool ft_round_due(bool show, bool steps, bool *of_steps)
{
    const bool gate_due = g_ft_rounds < FT_ROUNDS && g_pg_frames.frames >= k_ft_at[g_ft_rounds];
    const bool steps_due =
        g_ft_step_rounds < FT_STEP_ROUNDS && g_ft_step_frames >= k_ft_steps_at[g_ft_step_rounds];
    *of_steps = show || !gate_due;
    return *of_steps ? steps && steps_due : true;
}

/* From the present gate, at the start of each frame. steps: the frame before
   was one of several steps. */
static void ft_gate(bool show, bool steps)
{
    if (!g_o2n_gfx.diagnostics) {
        return;
    }
    g_ft_step_frames += steps ? 1 : 0;
    bool of_steps;
    if (!g_ft_on && ft_round_due(show, steps, &of_steps)) {
        g_ft_steps = of_steps;
        g_ft_gates = 0;
        g_ft_n = 0;
        __atomic_store_n(&g_ft_on, 1u, __ATOMIC_RELEASE);
    }
    if (!g_ft_on) {
        return;
    }
    const uint64_t frame = g_ft_steps ? g_ft_step_frames : g_pg_frames.frames;
    ft_ev(FT_GATE, show, (uint32_t)frame);
    g_ft_gates++;
    if (g_ft_gates < FT_GATES) {
        return;
    }
    __atomic_store_n(&g_ft_on, 0u, __ATOMIC_RELEASE);
    ft_print();
    if (g_ft_steps) {
        g_ft_step_rounds++;
    } else {
        g_ft_rounds++;
    }
}

/* An event of the service thread, what: NVN_FT_SV_*. */
void nvn_ft_service(uint32_t what, uint32_t a, uint32_t b)
{
    _Static_assert(FT_SV_FRAME - FT_SV_ACQUIRE == NVN_FT_SV_FRAME - NVN_FT_SV_ACQUIRE &&
                       FT_SV_REPLAY - FT_SV_ACQUIRE == NVN_FT_SV_REPLAY - NVN_FT_SV_ACQUIRE &&
                       FT_SV_CPU - FT_SV_ACQUIRE == NVN_FT_SV_CPU - NVN_FT_SV_ACQUIRE &&
                       FT_SV_GPU - FT_SV_ACQUIRE == NVN_FT_SV_GPU - NVN_FT_SV_ACQUIRE &&
                       FT_SV_LOAD - FT_SV_ACQUIRE == NVN_FT_SV_LOAD - NVN_FT_SV_ACQUIRE,
                   "both lists have the same order");
    if (what >= NVN_FT_SV_ACQUIRE && what <= NVN_FT_SV_FRAME) {
        ft_ev(FT_SV_ACQUIRE + (what - NVN_FT_SV_ACQUIRE), a, b);
    }
}

bool nvn_ft_active(void)
{
    return __atomic_load_n(&g_ft_on, __ATOMIC_ACQUIRE);
}

/* --- presents --------------------------------------------------------------------------------------- */

/* Whether something else holds this frame to the limit already: the present
   gate, whose k is chosen for it, and frames of several steps, both by how
   long nvn_dk.c present_frame keeps them on the display; and with
   gpu_present_wait = game a present interval that is slow enough at 60 Hz.
   There the game waits for its window texture, and a sleep here would count
   as its own work if it picks its frame rate by that. */
static bool present_held(int32_t interval, uint32_t fps)
{
    if ((g_fs_on || g_pg_on) && __atomic_exchange_n(&g_pg_seen, 0u, __ATOMIC_ACQ_REL)) {
        return true;
    }
    return g_nvn_present_game && interval > 0 && (uint64_t)interval * fps >= 60u &&
           __atomic_load_n(&g_nvn_post.on, __ATOMIC_ACQUIRE);
}

/* fps_limit: the presenting thread sleeps until its place in a fixed schedule
   before it hands the present over. Not the service thread, which all game
   threads need. */
static void present_limit(int32_t interval)
{
    static O2nFpsLimit pace;
    const uint32_t fps = g_o2n_gfx.fps_limit;
    if (!fps || present_held(interval, fps)) {
        return;
    }
    if (!pace.interval) {
        pace.interval = armGetSystemTickFreq() / fps;
        O2N_INFO("NVN: fps_limit: at most %u frames a second", fps);
    }
    const uint64_t early = o2n_fps_limit_wait(&pace, armGetSystemTick());
    if (early) {
        svcSleepThread((int64_t)armTicksToNs(early));
        COUNT(g_o2n_gfx.limit_ticks, early);
    }
}

/* present_pacing: a present that has to wait for a swapchain image was ready
   too early, and so was the input its frame used. So the presenting thread
   sleeps after a present, and the game's next frame begins later. How long is
   up to o2n_pace_step (o2n/fpsblock.h), from the image waits, which it learns
   up to two presents late, and from presents that came too late. */
static bool g_pace_on; /* gpu setting present_pacing */

bool o2n_nvn_present_pacing(void)
{
    return g_pace_on;
}

void o2n_nvn_set_present_pacing(bool wanted)
{
    g_pace_on = wanted;
}

/* The present now, of frames that are `period` us long: whether it came too
   late. More than two frames since the last present is no late frame: something
   else was going on, and what was seen before says nothing now. */
static bool pace_late(O2nPace *pace, uint32_t period)
{
    static uint64_t last;
    const uint64_t now = armGetSystemTick(), before = last;
    last = now;
    const uint64_t gap = before ? armTicksToNs(now - before) / 1000u : 0;
    if (gap > 2ull * period) {
        o2n_pace_restart(pace);
        return false;
    }
    return gap > period + period / 4u;
}

/* Whether there was a new wait for a swapchain image, and how long, in us. */
static bool pace_image_wait(uint64_t *us)
{
    static uint32_t seen;
    const uint32_t waits = __atomic_load_n(&g_o2n_gfx.acq_seq, __ATOMIC_ACQUIRE);
    *us = 0;
    if (waits == seen) {
        return false;
    }
    seen = waits;
    *us = armTicksToNs(__atomic_load_n(&g_o2n_gfx.acq_wait, __ATOMIC_RELAXED)) / 1000u;
    return true;
}

static void present_pace(void)
{
    static O2nPace pace;
    if (!g_pace_on) {
        return;
    }
    const uint32_t limit = g_o2n_gfx.fps_limit, period = 1000000u / (limit ? limit : 60u);
    const bool late = pace_late(&pace, period);
    uint64_t waited;
    const bool news = pace_image_wait(&waited);
    const uint32_t us = o2n_pace_step(&pace, news, waited, late, period);
    __atomic_store_n(&g_o2n_gfx.pace_now_us, us, __ATOMIC_RELAXED);
    __atomic_store_n(&g_o2n_gfx.pace_backoffs, pace.backoffs, __ATOMIC_RELAXED);
    if (!us) {
        return;
    }
    const uint64_t from = armGetSystemTick();
    svcSleepThread((int64_t)us * 1000);
    const uint64_t took = armGetSystemTick() - from;
    COUNT(g_o2n_gfx.pace_ticks, took);
    COUNT(g_o2n_gfx.pace_presents, 1u);
    COUNT(g_o2n_gfx.limit_ticks, took); /* like it, not a part of the frame's work */
}

/* The presenting thread's CPU time since its last present, and since its
   shown frame began: for the frame pacing report. If it is about as long as
   the frame, this thread is what limits the frame rate. */
static void present_cpu_note(void)
{
    static uint64_t last, last_tid;
    uint64_t cpu = 0, tid = 0;
    if (!thread_ticks(&cpu) || R_FAILED(svcGetThreadId(&tid, CUR_THREAD_HANDLE))) {
        return;
    }
    if (tid == last_tid && cpu >= last) {
        COUNT(g_o2n_gfx.present_cpu, cpu - last);
    }
    last = cpu;
    last_tid = tid;
    if (g_pg_show_t0 && pgate_mine()) {
        if (cpu >= g_pg_show_t0) {
            COUNT(g_o2n_gfx.present_show_cpu, cpu - g_pg_show_t0);
        }
        g_pg_show_t0 = 0;
    }
}

static uint64_t pair(int32_t lo, int32_t hi)
{
    return (uint32_t)lo | (uint64_t)(uint32_t)hi << 32;
}

/* Which thread presents: for the freeze samples (stall.c; its id now and then,
   as it can change) and for the timing of its kernel calls (gate.c). */
static void presenter_note(NvnWin *w)
{
    uint64_t tid = 0;
    const bool due = w->presents % 256 == 0;
    w->presents++;
    if (due && R_SUCCEEDED(svcGetThreadId(&tid, CUR_THREAD_HANDLE))) {
        __atomic_store_n(&g_o2n_gfx.present_tid, tid, __ATOMIC_RELAXED);
    }
    __atomic_store_n(&g_o2n_frame_tls, tls_self(), __ATOMIC_RELAXED);
    present_cpu_note();
}

/* How long the display shall hold this present (NVN_PRESENT_PACK). */
static uint64_t present_hold(void)
{
    if (pgate_mine()) {
        /* Hidden frames do not present; if one does, it is over now. */
        __atomic_store_n(&g_pg_skip, 0u, __ATOMIC_RELEASE);
    }
    const uint64_t by_gate = nvn_pgate_group();
    const uint32_t steps = steps_take();
    if (g_fs_on) {
        COUNT(g_fs_presents, 1u);
    }
    /* A frame of several steps: as long as fps_limit asks for, whatever the
       gate said. */
    return steps ? NVN_PRESENT_PACK(g_fs.k_min, steps) : by_gate;
}

static void nvnQueuePresentTexture(NvnQueue *q, NvnWin *w, int idx)
{
    FIRST("nvnQueuePresentTexture");
    NvnCall c = {.op = NC_PRESENT, .a = {queue_slot(q), w->slot}};
    const NvnWinHost *const h = win_host(w);
    if (!c.a[0] || !h) {
        return;
    }
    ft_ev(FT_PRESENT, 0, 0);
    presenter_note(w);

    /* All that belongs to this present is read now, as the console does:
       queued, it may run when the game has changed it for the next frame. */
    const int32_t interval = h->interval;
    c.a[2] = pair(idx, interval);
    present_limit(interval);
    live_step();
    c.a[3] = present_hold();
    c.a[4] = pair(h->crop[0], h->crop[1]);
    c.a[5] = pair(h->crop[2], h->crop[3]);
    present_room();
    post_or_run(&c, NULL, 0, 3);
    present_pace();
}

/* --- command buffers: memory and recordings
 ----------------------------------------------------
 *
 * What the game records goes into its own command memory as records of ours
 * (Rec* in nvn_priv.h; the recorder is src/common/nvn_cmd.c) and is replayed
 * by the service thread. From here to the events is the code a game runs most
 * often, thousands of times a frame. */

/* Its memory and the callbacks that bring more. */
static void nvnCommandBufferSetMemoryCallbackData(O2nNvnCmd *cmd, void *data)
{
    o2n_nvn_cmd_set_callback_data(cmd, data);
}

static void nvnCommandBufferSetMemoryCallback(O2nNvnCmd *cmd, O2nNvnMemCb more)
{
    o2n_nvn_cmd_set_callback(cmd, more);
}

static void nvnCommandBufferAddControlMemory(O2nNvnCmd *cmd, void *mem, size_t bytes)
{
    o2n_nvn_cmd_add_control(cmd, mem, bytes);
}

/* The pool's memory now holds records the CPU reads (NvnPoolHost.cmdmem).
   Read first: no writes to a line other threads use. */
static void cmdmem_note(const NvnPool *p)
{
    NvnPoolHost *host = pool_host(p);
    if (host && !__atomic_load_n(&host->cmdmem, __ATOMIC_RELAXED)) {
        __atomic_store_n(&host->cmdmem, true, __ATOMIC_RELAXED);
    }
}

static void cmdmem_refused(const NvnPool *p, int64_t off, size_t n, const void *caller)
{
    static uint32_t lines;
    if (__atomic_fetch_add(&lines, 1, __ATOMIC_RELAXED) >= 4) {
        return;
    }
    const NvnPool none = {0};
    const char *state = !p                           ? "null"
                        : p->magic == NVN_POOL_MAGIC ? "initialized"
                                                     : "not initialized";
    p = p ? p : &none;
    O2N_ERR("NVN: the game adds command memory that is not in its pool (pool %u, 0x%lx "
            "bytes, %s; the chunk at 0x%lx, 0x%lx bytes; called from 0x%lx): left out",
            p->slot, (unsigned long)p->size, state, (unsigned long)off, (unsigned long)n,
            (unsigned long)(uintptr_t)caller);
}

/* A chunk may end after its pool, but not begin there. The Switch 2 driver
   does not check, and a game can get there by rounding all its chunks up to
   0x200 bytes: the last 0x1c0 of a pool of 0x2000 are then added as 0x200.
   Without what is inside, records would be dropped. */
static void nvnCommandBufferAddCommandMemory(O2nNvnCmd *c, const NvnPool *p, int64_t off,
                                             size_t n)
{
    const bool begins = p && off >= 0 && (uint64_t)off <= p->size;
    const size_t room = begins ? (size_t)(p->size - (uint64_t)off) : 0;
    if (!begins || (n && !room)) {
        cmdmem_refused(p, off, n, __builtin_return_address(0));
        return;
    }
    if (n > room) {
        static uint32_t lines;
        if (__atomic_fetch_add(&lines, 1, __ATOMIC_RELAXED) < 4) {
            O2N_INFO("NVN: a chunk of command memory ends after its pool (pool %u, 0x%lx bytes; "
                     "the chunk at 0x%lx, 0x%lx bytes): only its 0x%lx bytes in the pool are used",
                     p->slot, (unsigned long)p->size, (unsigned long)off, (unsigned long)n,
                     (unsigned long)room);
        }
        n = room;
    }
    cmdmem_note(p);
    o2n_nvn_cmd_add_command(c, p->mem + off, n);
}

static bool nvnCommandBufferInitialize(O2nNvnCmd *cmd, void *dev)
{
    FIRST("nvnCommandBufferInitialize");
    o2n_nvn_cmd_init(cmd, dev);
    return true;
}

static void nvnCommandBufferFinalize(O2nNvnCmd *cmd)
{
    if (cmd->drops != 0) {
        O2N_ERR("NVN: %u record(s) of a command buffer are missing: its memory was used up",
                cmd->drops);
    }
    o2n_nvn_cmd_fini(cmd);
}

static void nvnCommandBufferBeginRecording(O2nNvnCmd *cmd)
{
    ft_count(FT_REC_BEGIN);
    o2n_nvn_cmd_begin(cmd);
}

/* The handle the game submits. */
static uint64_t nvnCommandBufferEndRecording(O2nNvnCmd *c)
{
    ft_count(FT_REC_END);
    uint64_t handle = o2n_nvn_cmd_end(c);
    if (!handle) {
        ONCE("NVN: no control memory was left to end a recording; the game gets handle 0");
    }
    return handle;
}

/* Puts finished recordings into this one, in order: a call refers to the
   pieces of the list, a copy records its commands again. One that fails does
   not stop the rest. */
static void add_lists(O2nNvnCmd *c, int n, const uint64_t *lists, bool copy)
{
    if (!lists) {
        return;
    }
    for (; n > 0; n--, lists++) {
        if (copy) {
            if (!o2n_nvn_cmd_copy(c, *lists, OP_DEFER)) {
                ONCE("NVN: CopyCommands: could not copy 0x%lx (command memory is out, or the "
                     "handle is no good list)",
                     (unsigned long)*lists);
            }
        } else if (!o2n_nvn_cmd_call(c, *lists)) {
            ONCE("NVN: CallCommands: could not call 0x%lx (control memory is out, or the handle "
                 "is no good list)",
                 (unsigned long)*lists);
        }
    }
}

static void nvnCommandBufferCallCommands(O2nNvnCmd *c, int n, const uint64_t *lists)
{
    add_lists(c, n, lists, false);
}

static void nvnCommandBufferCopyCommands(O2nNvnCmd *c, int n, const uint64_t *lists)
{
    add_lists(c, n, lists, true);
}

GETTER(nvnCommandBufferGetCommandMemorySize, O2nNvnCmd, size_t, (size_t)o->cmd_size)
GETTER(nvnCommandBufferGetControlMemorySize, O2nNvnCmd, size_t, (size_t)o->ctl_size)
GETTER(nvnCommandBufferGetCommandMemoryUsed, O2nNvnCmd, size_t, (size_t)o->cmd_used)
GETTER(nvnCommandBufferGetControlMemoryUsed, O2nNvnCmd, size_t, (size_t)o->ctl_used)
GETTER(nvnCommandBufferGetCommandMemoryFree, O2nNvnCmd, size_t, o2n_nvn_cmd_command_free(o))
GETTER(nvnCommandBufferGetControlMemoryFree, O2nNvnCmd, size_t, o2n_nvn_cmd_control_free(o))
GETTER(nvnCommandBufferGetMemoryCallback, O2nNvnCmd, O2nNvnMemCb, o->cb)
GETTER(nvnCommandBufferGetMemoryCallbackData, O2nNvnCmd, void *, o->cb_data)
GETTER(nvnCommandBufferIsRecording, O2nNvnCmd, bool, o->recording != 0)
GETTER(nvnCommandBufferGetCopyRowStride, O2nNvnCmd, int64_t, o->copy_row)
GETTER(nvnCommandBufferGetCopyImageStride, O2nNvnCmd, int64_t, o->copy_image)
SETTER(nvnCommandBufferSetCopyRowStride, O2nNvnCmd, int64_t, copy_row)
SETTER(nvnCommandBufferSetCopyImageStride, O2nNvnCmd, int64_t, copy_image)

/* An NVNboolean the game passes: one byte, the rest of the register is junk. */
static bool nvn_bool(uint32_t v)
{
    return (v & 0xFFu) != 0;
}

/* --- command buffers: modes of the recorder ------------------------------------------------- */

/* There is one kind of record here, and what the modes change on the Switch 2
   is not known. */
static void nvnCommandBufferSetRecordingMode(O2nNvnCmd *c, int mode)
{
    NOTE_ONCE("NVN: the game wants command buffer recording mode %d; there is one mode only, so "
              "this changes nothing",
              mode);
}

/* NVN2, prototypes guessed. When memory runs out, the recorder always asks
   the game's callback. */
static void nvnCommandBufferSetCommandMemoryCallbackEnabled(O2nNvnCmd *c, uint32_t e)
{
    if (!nvn_bool(e)) {
        NOTE_ONCE("NVN: the game turned its command memory callback off, but recording still needs "
                  "it and calls it");
    }
}

static void nvnCommandBufferSetControlMemoryCallbackEnabled(O2nNvnCmd *c, uint32_t e)
{
    if (!nvn_bool(e)) {
        NOTE_ONCE("NVN: the game turned its control memory callback off, but recording still needs "
                  "it and calls it");
    }
}

/* NVN2: the pipeline of the next draws, set after each program bind: 0
   vertex, 1 task and mesh, 2 mesh. The Switch 2 driver writes it to method
   0xe26 of the 3D class (and 0 to 0xe3e). The Switch 1 GPU has only the
   first, and DrawMeshTasks draws nothing. */
static void nvnCommandBufferSetGeometryProcessingMode(O2nNvnCmd *c, int mode)
{
    if (mode) {
        ONCE("NVN: geometry processing mode %d wants mesh shaders, which this GPU does not have; "
             "vertex shaders go on",
             mode);
    }
}

/* --- records ----------------------------------------------------------------------------------- */

/* Appends a record of type T; the rest are its fields, only worked out if
   there is room for it. */
#define RECORD(c, op, T, ...)                                                                      \
    do {                                                                                           \
        T *rec_ = o2n_nvn_cmd_put((c), (op), sizeof(T));                                           \
        if (rec_) {                                                                                \
            *rec_ = (T){__VA_ARGS__};                                                              \
        }                                                                                          \
    } while (0)

/* An NVN command that needs one call: its parameters after the command
   buffer, in parentheses, and the call. */
#define CMD_ARGS(...) , __VA_ARGS__
#define CMD(name, args, call)                                                                      \
    static void nvnCommandBuffer##name(O2nNvnCmd *c CMD_ARGS args)                                 \
    {                                                                                              \
        call;                                                                                      \
    }

/* The bits of a float, as the word records have it. */
static uint32_t float_bits(float f)
{
    union {
        float f;
        uint32_t u;
    } v = {f};
    return v.u;
}

/* A record of n words, for the caller to fill in; NULL if there is no room. */
static uint32_t *put_words(O2nNvnCmd *c, uint32_t op, uint32_t n)
{
    RecWords *r = o2n_nvn_cmd_put(c, op, sizeof(*r) + n * 4);
    if (!r) {
        return NULL;
    }
    *r = (RecWords){.n = n};
    return r->words;
}

static bool put1(O2nNvnCmd *c, uint32_t op, uint32_t a)
{
    uint32_t *w = put_words(c, op, 1);
    if (w) {
        *w = a;
    }
    return w != NULL;
}

static void put3(O2nNvnCmd *c, uint32_t op, uint32_t a, uint32_t b, uint32_t d)
{
    uint32_t *w = put_words(c, op, 3);
    if (w) {
        w[0] = a;
        w[1] = b;
        w[2] = d;
    }
}

/* n state objects of the game of `each` words. */
static void put_states(O2nNvnCmd *c, uint32_t op, int n, const void *states, uint32_t each)
{
    if ((uint32_t)n > 32) {
        return;
    }
    const uint32_t bytes = (uint32_t)n * each * 4;
    RecWords *r = o2n_nvn_cmd_put(c, op, sizeof(*r) + bytes);
    if (r) {
        *r = (RecWords){.n = (uint32_t)n};
        if (bytes) {
            o2n_memcpy(r->words, states, bytes);
        }
    }
}

/* One of the small states (ST_*): its tag and n words. */
static void put_st(O2nNvnCmd *c, uint32_t tag, uint32_t n, const void *words)
{
    uint32_t *w = put_words(c, OP_STATE, 1 + n);
    if (w) {
        *w++ = tag;
        if (n) {
            o2n_memcpy(w, words, n * 4u);
        }
    }
}

static void put_st1(O2nNvnCmd *c, uint32_t tag, uint32_t word)
{
    put_st(c, tag, 1, &word);
}

/* A call the replay can only count (U_*). The game's other arguments do not
   matter, so they are left out here. */
#define CANNOT(name, what)                                                                         \
    static void nvnCommandBuffer##name(O2nNvnCmd *c)                                               \
    {                                                                                              \
        put3(c, OP_UNSUPPORTED, what, 0, 0);                                                       \
    }
CANNOT(BeginTransformFeedback, U_XFB_BEGIN)
CANNOT(EndTransformFeedback, U_XFB_END)
CANNOT(PauseTransformFeedback, U_XFB_PAUSE)
CANNOT(ResumeTransformFeedback, U_XFB_RESUME)
CANNOT(BindTransformFeedbackBuffer, U_XFB_BIND) /* BindTransformFeedbackBuffers too */
CANNOT(DrawTransformFeedback, U_XFB_DRAW)
CANNOT(DrawTexture, U_DRAW_TEXTURE)
CANNOT(SetProgramSubroutines, U_SUBROUTINES)
CANNOT(SetComputeEnableConditional, U_CONDITIONAL) /* SetCopyEnableConditional too */

/* --- render targets, viewports, clears ---------------------------------------------------------- */

/* A texture and its view as a record has them, both possibly NULL. */
static RecTarget target(const NvnTex *t, const NvnView *v)
{
    RecTarget r = {0};
    if (t) {
        r.tex = tex_slot(t);
    }
    if (v) {
        r.view = *v;
    }
    return r;
}

static void nvnCommandBufferSetRenderTargets(O2nNvnCmd *c, int n, const NvnTex *const *color,
                                             const NvnView *const *color_view,
                                             const NvnTex *depth, const NvnView *depth_view)
{
    RecRenderTargets *r = o2n_nvn_cmd_put(c, OP_RENDER_TARGETS, sizeof(*r));
    if (!r) {
        return;
    }
    n = n < 0 ? 0 : n > 8 ? 8 : n;
    r->ncolor = (uint32_t)n;
    r->reserved = 0;
    /* What is drawn makes data the CPU tiled into them old. */
    tiled_drop(depth, true);
    r->depth = target(depth, depth_view);
    for (int i = 0; i < 8; i++) {
        const NvnTex *t = i < n && color ? color[i] : NULL;
        if (t) {
            tiled_drop(t, true);
        }
        r->color[i] = target(t, i < n && color_view ? color_view[i] : NULL);
    }
}

/* n of the 16 viewports, scissors or depth ranges from `first` on: `each`
   words of each, floats or integers. */
static void put_array(O2nNvnCmd *c, uint32_t op, int first, int n, const void *words,
                      uint32_t each)
{
    if (first < 0 || n <= 0 || first > 16 - n || !words) {
        return;
    }
    const uint32_t bytes = (uint32_t)n * each * 4;
    RecFloats *r = o2n_nvn_cmd_put(c, op, sizeof(*r) + bytes);
    if (r) {
        r->first = (uint32_t)first;
        r->n = (uint32_t)n;
        o2n_memcpy(r->v, words, bytes);
    }
}

/* 320 wide or more, and about 16:9. */
static bool screen_like(float width, float height)
{
    const float off = width * 9.0f - height * 16.0f;
    return !(width < 320.0f || off * off > width * width * 2.0f);
}

/* Adds a size to the list. False if it is in there, or the list is full. */
static bool viewport_size_new(uint32_t size)
{
    static uint32_t sizes[16], count;
    const uint32_t most = sizeof(sizes) / sizeof(sizes[0]), have = COUNTED(count);
    uint32_t at = 0;
    while (at < have && at < most && sizes[at] != size) {
        at++;
    }
    if (at < have || at == most) {
        return false;
    }
    at = __atomic_fetch_add(&count, 1, __ATOMIC_RELAXED); /* another thread may add too */
    if (at >= most) {
        return false;
    }
    sizes[at] = size;
    return true;
}

/* Diagnostics: who sets the viewport of a scene. That helps to find the code
   in a game that picks its scene size. The first 16 sizes that look like a
   screen (no shadow map or cube face). The addresses are raw, as a game
   thread cannot name modules: take off what the log gives for "mapped main
   at". */
static void viewport_seen(const float *v, uint64_t lr, const void *fp)
{
    if (!g_o2n_gfx.diagnostics || !screen_like(v[2], v[3])) {
        return;
    }
    const uint32_t w = (uint32_t)v[2], h = (uint32_t)v[3];
    if (viewport_size_new(w << 16 | (h & 0xFFFFu))) {
        uint64_t from[NVN_TEX_CALLERS] = {0};
        game_callers(fp, from, NVN_TEX_CALLERS);
        O2N_INFO("NVN: viewport %ux%u at %u,%u first set from 0x%lx < 0x%lx < 0x%lx < 0x%lx < "
                 "0x%lx (raw addresses)",
                 (unsigned)w, (unsigned)h, (unsigned)v[0], (unsigned)v[1], (unsigned long)lr,
                 (unsigned long)from[0], (unsigned long)from[1], (unsigned long)from[2],
                 (unsigned long)from[3]);
    }
}
/* The caller and frame of the NVN function this is used in. */
#define VIEWPORT_SEEN(v)                                                                           \
    viewport_seen((v), (uint64_t)(uintptr_t)__builtin_return_address(0),                           \
                  __builtin_frame_address(0))

static void nvnCommandBufferSetViewports(O2nNvnCmd *c, int first, int n, const float *v)
{
    if (first == 0 && n > 0) {
        VIEWPORT_SEEN(v);
    }
    put_array(c, OP_VIEWPORTS, first, n, v, 4);
}

static void nvnCommandBufferSetViewport(O2nNvnCmd *c, int x, int y, int w, int h)
{
    const float v[4] = {(float)x, (float)y, (float)w, (float)h};
    VIEWPORT_SEEN(v);
    put_array(c, OP_VIEWPORTS, 0, 1, v, 4);
}

CMD(SetScissors, (int first, int n, const int *r), put_array(c, OP_SCISSORS, first, n, r, 4))
CMD(SetScissor, (int x, int y, int w, int h),
    put_array(c, OP_SCISSORS, 0, 1, ((const int[4]){x, y, w, h}), 4))
CMD(SetDepthRanges, (int first, int n, const float *r),
    put_array(c, OP_DEPTH_RANGES, first, n, r, 2))
CMD(SetDepthRange, (float near, float far),
    put_array(c, OP_DEPTH_RANGES, 0, 1, ((const float[2]){near, far}), 2))

/* ClearColori and ClearColorui too: the value goes to the GPU as it is, and
   the target's format says what it means. */
static void nvnCommandBufferClearColor(O2nNvnCmd *c, int index, const void *rgba, int mask)
{
    RecClearColor *r = rgba ? o2n_nvn_cmd_put(c, OP_CLEAR_COLOR, sizeof(*r)) : NULL;
    if (r) {
        r->index = (uint32_t)index;
        r->mask = (uint32_t)mask;
        o2n_memcpy(r->rgba, rgba, sizeof(r->rgba));
    }
}

CMD(ClearDepthStencil, (float depth, uint32_t depth_mask, int stencil, int stencil_mask),
    RECORD(c, OP_CLEAR_DS, RecClearDs, depth, depth_mask, (uint32_t)stencil,
           (uint32_t)stencil_mask))

/* ClearTexturei and ClearTextureui too, as above. */
static void nvnCommandBufferClearTexture(O2nNvnCmd *c, const NvnTex *t, const NvnView *v,
                                         const NvnCopyRegion *region, const void *rgba, int mask)
{
    if (!region || !rgba) {
        return;
    }
    tex_gpu_written(t, "a texture clear");
    RecClearTex *r = o2n_nvn_cmd_put(c, OP_CLEAR_TEX, sizeof(*r));
    if (r) {
        r->dst = target(t, v);
        r->r = *region;
        r->mask = (uint32_t)mask;
        r->reserved = 0;
        o2n_memcpy(r->rgba, rgba, sizeof(r->rgba));
    }
}

CMD(DiscardColor, (int i), put_st1(c, ST_DISCARD_COLOR, (uint32_t)i))

static void nvnCommandBufferDiscardDepthStencil(O2nNvnCmd *c)
{
    put_st(c, ST_DISCARD_DS, 0, NULL);
}

static void nvnCommandBufferResolveDepthBuffer(O2nNvnCmd *c)
{
    put_st(c, ST_RESOLVE_DEPTH, 0, NULL);
}

/* --- state --------------------------------------------------------------------------------------- */

CMD(BindVertexAttribState, (int n, const NvnVertexAttribState *s),
    put_states(c, OP_VATTRIB, n, s, 1))
CMD(BindVertexStreamState, (int n, const NvnVertexStreamState *s),
    put_states(c, OP_VSTREAM, n, s, 2))
CMD(BindBlendState, (const NvnBlendState *s), put_states(c, OP_BLEND, 1, s, 2))
CMD(BindColorState, (const NvnColorState *s), put_states(c, OP_COLOR, 1, s, 1))
CMD(BindChannelMaskState, (const NvnChannelMaskState *s), put_states(c, OP_CHMASK, 1, s, 1))
CMD(BindDepthStencilState, (const NvnDepthStencilState *s),
    put_states(c, OP_DEPTH_STENCIL, 1, s, 2))
CMD(BindPolygonState, (const NvnPolygonState *s), put_states(c, OP_POLYGON, 1, s, 1))
CMD(BindMultisampleState, (const NvnMultisampleState *s),
    put_states(c, OP_MULTISAMPLE, 1, s, 2))

CMD(SetPrimitiveRestart, (uint32_t on, int index),
    put3(c, OP_PRIM_RESTART, on, (uint32_t)index, 0))
CMD(SetPatchSize, (int n), put3(c, OP_PATCH_SIZE, (uint32_t)n, 0, 0))
CMD(SetRasterizerDiscard, (uint32_t on), put3(c, OP_RAST_DISCARD, on, 0, 0))
CMD(SetPolygonOffsetClamp, (float factor, float units, float clamp),
    put3(c, OP_POLY_OFFSET, float_bits(factor), float_bits(units), float_bits(clamp)))
CMD(SetDepthBounds, (uint32_t on, float lo, float hi),
    put3(c, OP_DEPTH_BOUNDS, nvn_bool(on), float_bits(lo), float_bits(hi)))
/* OP_STENCIL: which value (0 write mask, 1 reference, 2 value mask), the faces
   and the value. */
CMD(SetStencilMask, (int face, int v), put3(c, OP_STENCIL, 0, (uint32_t)face, (uint32_t)v))
CMD(SetStencilRef, (int face, int v), put3(c, OP_STENCIL, 1, (uint32_t)face, (uint32_t)v))
CMD(SetStencilValueMask, (int face, int v), put3(c, OP_STENCIL, 2, (uint32_t)face, (uint32_t)v))

CMD(SetAlphaRef, (float ref), put_st1(c, ST_ALPHA_REF, float_bits(ref)))
CMD(SetLineWidth, (float w), put_st1(c, ST_LINE_WIDTH, float_bits(w)))
CMD(SetPointSize, (float s), put_st1(c, ST_POINT_SIZE, float_bits(s)))
CMD(SetSampleMask, (int m), put_st1(c, ST_SAMPLE_MASK, (uint32_t)m))
CMD(SetDepthClamp, (uint32_t on), put_st1(c, ST_DEPTH_CLAMP, nvn_bool(on)))
CMD(SetConservativeRasterEnable, (uint32_t on), put_st1(c, ST_CONSERVATIVE, nvn_bool(on)))
CMD(SetConservativeRasterDilate, (float d), put_st1(c, ST_DILATE, float_bits(d)))
CMD(SetSubpixelPrecisionBias, (int x, int y),
    put_st(c, ST_SUBPIXEL_BIAS, 2, ((const int[2]){x, y})))
/* Arrays, all or nothing. */
CMD(SetBlendColor, (const float *rgba), if (rgba) put_st(c, ST_BLEND_COLOR, 4, rgba))
CMD(SetOuterTessellationLevels, (const float *v), if (v) put_st(c, ST_TESS_OUTER, 4, v))
CMD(SetInnerTessellationLevels, (const float *v), if (v) put_st(c, ST_TESS_INNER, 2, v))
CMD(BindCoverageModulationTable, (const float *v), if (v) put_st(c, ST_COVERAGE_TABLE, 16, v))

/* NVN2: the vertex that gives a flat-shaded primitive its values, 0 the
   first, 1 the last. The console's driver has the same values in the 3D
   class's SET_PROVOKING_VERTEX (0x1684; nxnative) as deko3d in its
   rasterizer state (nvn_dk.c rast_bind). */
static void nvnCommandBufferSetProvokingVertexMode(O2nNvnCmd *c, int mode)
{
    NOTE_ONCE("NVN: SetProvokingVertexMode %d (the %s vertex) first set", mode,
              mode ? "last" : "first");
    put_st1(c, ST_PROVOKING, mode != 0);
}

/* An NVNviewportSwizzle is four ints, x to w, with deko3d's values: recorded
   as the bytes of a word. */
static void nvnCommandBufferSetViewportSwizzles(O2nNvnCmd *c, int first, int n, const int *sw)
{
    if (first < 0 || n <= 0 || first > 16 - n || !sw) {
        return;
    }
    uint32_t v[2 + 16] = {(uint32_t)first, (uint32_t)n};
    for (int i = 0; i < n * 4; i++) {
        v[2 + i / 4] |= (uint32_t)(sw[i] & 7) << i % 4 * 8;
    }
    put_st(c, ST_VIEWPORT_SWIZZLE, 2 + (uint32_t)n, v);
}

CMD(SetRenderEnable, (uint32_t on), put_st1(c, ST_RENDER_ENABLE, nvn_bool(on)))
/* NVN2, taken to be like SetRenderEnable. */
CMD(SetComputeEnable, (uint32_t on), put_st1(c, ST_COMPUTE_ENABLE, nvn_bool(on)))
CMD(SetCopyEnable, (uint32_t on), put_st1(c, ST_COPY_ENABLE, nvn_bool(on)))

/* Until the next SetRenderEnable, draws only while two counter reports, the
   64-bit values at a and a + 16, are equal (mode 0) or are not (1). This is
   the 3D engine's render condition, which the Switch 1 driver sets with the
   address and mode 3 or 4 at method 0x554, and for other modes not at all. */
static void nvnCommandBufferSetRenderEnableConditional(O2nNvnCmd *c, int mode, uint64_t a)
{
    enum { WHILE_EQUAL, WHILE_NOT, MODES };
    static bool noted;
    const uint64_t counters = game_buf_addr(a, 32, "conditional render's counters", &noted);
    if (counters && (uint32_t)mode < MODES) {
        const uint32_t cond[] = {(uint32_t)mode, (uint32_t)counters, (uint32_t)(counters >> 32)};
        NOTE_ONCE("NVN: the game's first SetRenderEnableConditional: mode %d (draws run if the "
                  "two counters are %s), counters at 0x%lx, GPU 0x%lx",
                  mode, mode == WHILE_EQUAL ? "equal" : "not equal", (unsigned long)a,
                  (unsigned long)counters);
        put_st(c, ST_RENDER_COND, sizeof(cond) / sizeof(cond[0]), cond);
    } else {
        put3(c, OP_UNSUPPORTED, U_CONDITIONAL, 0, 0);
    }
}

/* --- binds ----------------------------------------------------------------------------------------- */

/* NVNbufferRange */
typedef struct {
    uint64_t addr, size;
} NvnBufferRange;

static void nvnCommandBufferBindProgram(O2nNvnCmd *c, const NvnProg *p, int stages)
{
    RECORD(c, OP_PROGRAM, RecProgram, p && p->magic == NVN_PROG_MAGIC ? p->slot : 0,
           (uint32_t)stages);
}

static void put_buffer(O2nNvnCmd *c, uint32_t op, int stage, int i, uint64_t a, uint64_t n)
{
    static const char *const what[3] = {"uniform buffer bind", "storage buffer bind",
                                        "vertex buffer bind"};
    static bool noted[3];
    const uint32_t k = op == OP_UBO ? 0 : op == OP_SSBO ? 1 : 2;
    RECORD(c, op, RecBuffer, (uint32_t)stage, (uint32_t)i,
           game_buf_addr(a, n, what[k], &noted[k]), n);
}

static void put_buffers(O2nNvnCmd *c, uint32_t op, int stage, int first, int n,
                        const NvnBufferRange *b)
{
    for (int i = 0; b && i < n; i++) {
        put_buffer(c, op, stage, first + i, b[i].addr, b[i].size);
    }
}

static void put_handle(O2nNvnCmd *c, uint32_t op, int stage, int i, uint64_t h)
{
    RECORD(c, op, RecHandle, (uint32_t)stage, (uint32_t)i, h);
}

static void put_handles(O2nNvnCmd *c, uint32_t op, int stage, int first, int n, const uint64_t *h)
{
    for (int i = 0; h && i < n; i++) {
        put_handle(c, op, stage, first + i, h[i]);
    }
}

CMD(BindUniformBuffer, (int st, int i, uint64_t a, size_t n), put_buffer(c, OP_UBO, st, i, a, n))
CMD(BindStorageBuffer, (int st, int i, uint64_t a, size_t n), put_buffer(c, OP_SSBO, st, i, a, n))
CMD(BindVertexBuffer, (int i, uint64_t a, size_t n), put_buffer(c, OP_VBUF, 0, i, a, n))
CMD(BindUniformBuffers, (int st, int first, int n, const NvnBufferRange *b),
    put_buffers(c, OP_UBO, st, first, n, b))
CMD(BindStorageBuffers, (int st, int first, int n, const NvnBufferRange *b),
    put_buffers(c, OP_SSBO, st, first, n, b))
CMD(BindVertexBuffers, (int first, int n, const NvnBufferRange *b),
    put_buffers(c, OP_VBUF, 0, first, n, b))

/* Separate textures and samplers: the shader puts the two together, so the
   replay keeps them in tables like the driver's (nvn_dk.c c2_word). */
CMD(BindTexture, (int st, int i, uint64_t h), put_handle(c, OP_TEXTURE, st, i, h))
CMD(BindImage, (int st, int i, uint64_t h), put_handle(c, OP_IMAGE, st, i, h))
CMD(BindSeparateTexture, (int st, int i, uint64_t h), put_handle(c, OP_SEP_TEXTURE, st, i, h))
CMD(BindSeparateSampler, (int st, int i, uint64_t h), put_handle(c, OP_SEP_SAMPLER, st, i, h))
CMD(BindTextures, (int st, int first, int n, const uint64_t *h),
    put_handles(c, OP_TEXTURE, st, first, n, h))
CMD(BindImages, (int st, int first, int n, const uint64_t *h),
    put_handles(c, OP_IMAGE, st, first, n, h))
CMD(BindSeparateTextures, (int st, int first, int n, const uint64_t *h),
    put_handles(c, OP_SEP_TEXTURE, st, first, n, h))
CMD(BindSeparateSamplers, (int st, int first, int n, const uint64_t *h),
    put_handles(c, OP_SEP_SAMPLER, st, first, n, h))

static void put_pool(O2nNvnCmd *c, uint32_t op, const NvnDescPool *p)
{
    if (!p || p->magic != NVN_DPOOL_MAGIC) {
        ONCE("NVN: a pool of textures or samplers was bound that nobody had initialized");
        return;
    }
    const uint64_t bytes = (uint64_t)at_least_one(p->n) * DESC_SIZE;
    const uint64_t gpu = pool_addr(p->pool, p->off, bytes, NVN_RANGE_DATA);
    RECORD(c, op, RecPool, .addr = gpu, .n = (uint32_t)p->n);
}
CMD(SetTexturePool, (const NvnDescPool *p), put_pool(c, OP_TEX_POOL, p))
CMD(SetSamplerPool, (const NvnDescPool *p), put_pool(c, OP_SAMP_POOL, p))

/* --- deferred binds and push constants -----------------------------------------------------------
 *
 * NVN2's deferred commands take a pointer, and what it points at is read at
 * the submit: the Switch 2 driver does it in nvnQueueSubmitCommands, and a
 * game may put new values there as soon as that returns. Such a command is an
 * OP_DEFER with the real record in it, which has a gap for the values, and
 * the pointer. The commands of one call begin a piece of the recording, so
 * defer_snapshot, which fills the gaps, need only look at piece starts. */

/* Records op with `payload` bytes, of which the n at `at` are read from src
   later. The payload, all zero, or NULL. */
static void *put_defer(O2nNvnCmd *c, uint32_t op, size_t payload, size_t at, size_t n,
                       const void *src)
{
    /* From now on each submit looks for such records. */
    __atomic_store_n(&g_defer_used, true, __ATOMIC_RELAXED);
    RecDefer *d = o2n_nvn_cmd_put(c, OP_DEFER, (uint32_t)(sizeof(*d) + payload));
    if (!d) {
        return NULL;
    }
    *d = (RecDefer){op, (uint16_t)at, (uint16_t)n, (uint64_t)(uintptr_t)src};
    o2n_memset(d + 1, 0, payload);
    return d + 1;
}

/* n binds from slot `first` on, whose values are read from the game's array
   at the submit: handles, or buffer ranges. RecHandle and RecBuffer both have
   the stage, the slot and then just such a value of `each` bytes. */
enum { BIND_VALUE = offsetof(RecHandle, handle) };
_Static_assert(sizeof(RecHandle) == BIND_VALUE + sizeof(uint64_t), "RecHandle ends with a handle");
_Static_assert(offsetof(RecBuffer, addr) == BIND_VALUE &&
                   offsetof(RecBuffer, size) == BIND_VALUE + offsetof(NvnBufferRange, size) &&
                   sizeof(RecBuffer) == BIND_VALUE + sizeof(NvnBufferRange),
               "RecBuffer ends with an NvnBufferRange");

static void defer_binds(O2nNvnCmd *c, uint32_t op, int stage, int first, int n,
                        const void *values, size_t each)
{
    const uint8_t *value = values;
    uint32_t slot = (uint32_t)first;
    o2n_nvn_cmd_split(c);
    for (int left = value ? n : 0; left > 0; left--, value += each) {
        uint32_t *bind = put_defer(c, op, BIND_VALUE + each, BIND_VALUE, each, value);
        if (!bind) {
            return;
        }
        bind[0] = (uint32_t)stage;
        bind[1] = slot++;
    }
}

CMD(BindTexturesDeferred, (int st, int first, int n, const uint64_t *h),
    defer_binds(c, OP_TEXTURE, st, first, n, h, sizeof(*h)))
CMD(BindImagesDeferred, (int st, int first, int n, const uint64_t *h),
    defer_binds(c, OP_IMAGE, st, first, n, h, sizeof(*h)))
CMD(BindSeparateTexturesDeferred, (int st, int first, int n, const uint64_t *h),
    defer_binds(c, OP_SEP_TEXTURE, st, first, n, h, sizeof(*h)))
CMD(BindSeparateSamplersDeferred, (int st, int first, int n, const uint64_t *h),
    defer_binds(c, OP_SEP_SAMPLER, st, first, n, h, sizeof(*h)))
CMD(BindUniformBuffersDeferred, (int st, int first, int n, const NvnBufferRange *b),
    defer_binds(c, OP_UBO, st, first, n, b, sizeof(*b)))
CMD(BindStorageBuffersDeferred, (int st, int first, int n, const NvnBufferRange *b),
    defer_binds(c, OP_SSBO, st, first, n, b, sizeof(*b)))

/* The deferred record in the `room` bytes at p, NULL if there is none or not
   all of it. *size: up to the next record. */
static RecDefer *defer_at(uint8_t *p, size_t room, uint32_t *size)
{
    enum { HEAD = 2 * sizeof(uint32_t) }; /* a record's op and size, itself counted */
    const uint32_t *const head = (const uint32_t *)p;
    RecDefer *const d = (RecDefer *)(p + HEAD);
    if (room < HEAD + sizeof(*d) || head[0] != OP_DEFER || head[1] > room) {
        return NULL;
    }
    *size = head[1];
    return *size >= HEAD + sizeof(*d) + d->at + d->n ? d : NULL;
}

/* Reads the value of one deferred record. */
static void defer_fill(RecDefer *d)
{
    static bool noted[2];
    uint8_t *const record = (uint8_t *)(d + 1);
    const bool ssbo = d->op == OP_SSBO;
    o2n_memcpy(record + d->at, (const void *)(uintptr_t)d->src, d->n);
    if (ssbo || d->op == OP_UBO) {
        RecBuffer *const bind = (RecBuffer *)record;
        const char *const what =
            ssbo ? "deferred storage buffer bind" : "deferred uniform buffer bind";
        bind->addr = game_buf_addr(bind->addr, bind->size, what, &noted[ssbo]);
    }
}

/* Reads the values of the deferred records at the start of a piece. */
static void defer_piece(uint8_t *p, const uint8_t *end)
{
    uint32_t size;
    for (RecDefer *d; (d = defer_at(p, (size_t)(end - p), &size)); p += size) {
        defer_fill(d);
    }
}

/* The same for a whole command handle, on the thread that submits it. */
static void defer_snapshot(uint64_t handle)
{
    const uint64_t *next = (const uint64_t *)(uintptr_t)handle;
    uint32_t left = O2N_NVN_WALK_MAX_ENTRIES; /* a list may lead back into itself */
    while (next && (uintptr_t)next % 8 == 0 && left--) {
        const uint64_t entry = *next;
        uint8_t *const to = (uint8_t *)(uintptr_t)((entry & O2N_NVN_CTL_ADDR_MASK) << 3);
        switch (entry >> 62) {
        case O2N_NVN_CTL_LINK:
            next = (const uint64_t *)to;
            break;
        case O2N_NVN_CTL_PIECE:
            defer_piece(to, to + ((entry >> 44 & O2N_NVN_CTL_LEN_MASK) << 3));
            next++;
            break;
        default:
            return;
        }
    }
}

/* Where in their group n bytes at off of push constant block `block` begin;
   O2N_PUSH_GROUP if they are not whole words of the group. */
static uint32_t push_place(uint64_t block, uint64_t off, uint64_t n)
{
    if (block < O2N_PUSH_GROUP / O2N_PUSH_BLOCK && off < O2N_PUSH_GROUP) {
        const uint32_t at = (uint32_t)(block * O2N_PUSH_BLOCK + off);
        if (at < O2N_PUSH_GROUP && n - 1 < O2N_PUSH_GROUP - at && ((at | n) & 3) == 0) {
            return at;
        }
    }
    return O2N_PUSH_GROUP;
}

/* NVN2 push constants, n bytes into a block at off. The graphics stages share
   a group of blocks, compute has one of its own. Deferred: data is read at
   the submit. */
static void push_const(O2nNvnCmd *c, bool compute, uint64_t block, uint64_t off, uint64_t n,
                       const void *data, bool deferred)
{
    const uint32_t at = data ? push_place(block, off, n) : O2N_PUSH_GROUP;
    if (at == O2N_PUSH_GROUP) {
        ONCE("NVN: push constants for block %lu at 0x%lx (0x%lx bytes) are ignored: there are 8 "
             "blocks of 0x100 bytes, filled word by word",
             (unsigned long)block, (unsigned long)off, (unsigned long)n);
        return;
    }
    RecPush *r;
    if (deferred) {
        o2n_nvn_cmd_split(c);
        r = put_defer(c, OP_PUSH_CONST, sizeof(*r) + n, sizeof(*r), n, data);
    } else {
        r = o2n_nvn_cmd_put(c, OP_PUSH_CONST, (uint32_t)(sizeof(*r) + n));
    }
    if (!r) {
        return;
    }
    *r = (RecPush){.compute = compute, .offset = (uint16_t)at, .size = (uint32_t)n};
    if (!deferred) {
        o2n_memcpy(r->data, data, n);
    }
}
CMD(PushGraphicsConstants, (uint64_t block, uint64_t off, uint64_t n, const void *data),
    push_const(c, false, block, off, n, data, false))
CMD(PushGraphicsConstantsDeferred, (uint64_t block, uint64_t off, uint64_t n, const void *data),
    push_const(c, false, block, off, n, data, true))
CMD(PushComputeConstants, (uint64_t block, uint64_t off, uint64_t n, const void *data),
    push_const(c, true, block, off, n, data, false))
CMD(PushComputeConstantsDeferred, (uint64_t block, uint64_t off, uint64_t n, const void *data),
    push_const(c, true, block, off, n, data, true))

/* --- draws and dispatches ---------------------------------------------------------------------------- */

static void put_draw(O2nNvnCmd *c, int prim, int first, int n, int base_instance, int instances)
{
    RECORD(c, OP_DRAW, RecDraw, .prim = (uint32_t)prim, .first = (uint32_t)first,
           .count = (uint32_t)n, .base_instance = (uint32_t)base_instance,
           .instances = (uint32_t)instances);
}
CMD(DrawArrays, (int prim, int first, int n), put_draw(c, prim, first, n, 0, 1))
CMD(DrawArraysInstanced, (int prim, int first, int n, int base_instance, int instances),
    put_draw(c, prim, first, n, base_instance, instances))

/* NVNindexType: bytes, shorts, ints. */
static uint32_t index_size(int type)
{
    return type == 0 ? 1 : type == 1 ? 2 : 4;
}

static void put_draw_idx(O2nNvnCmd *c, int prim, int type, int n, uint64_t ib, int base_vertex,
                         int base_instance, int instances)
{
    static bool noted;
    /* The address is for all indices: a GPU block with only the first of
       them would not do. */
    RECORD(c, OP_DRAW_IDX, RecDrawIdx, .prim = (uint32_t)prim, .type = (uint32_t)type,
           .count = (uint32_t)n, .base_vertex = base_vertex,
           .base_instance = (uint32_t)base_instance, .instances = (uint32_t)instances,
           .ib = game_idx_addr(ib, n > 0 ? (uint64_t)n * index_size(type) : 1,
                               "indexed draw's index buffer", &noted));
}
CMD(DrawElements, (int prim, int type, int n, uint64_t ib),
    put_draw_idx(c, prim, type, n, ib, 0, 0, 1))
CMD(DrawElementsBaseVertex, (int prim, int type, int n, uint64_t ib, int base_vertex),
    put_draw_idx(c, prim, type, n, ib, base_vertex, 0, 1))
CMD(DrawElementsInstanced,
    (int prim, int type, int n, uint64_t ib, int base_vertex, int base_instance, int instances),
    put_draw_idx(c, prim, type, n, ib, base_vertex, base_instance, instances))

/* How many bytes from ib on n indexed indirect draws read, going by what the
   CPU sees now in their arguments (at args, stride apart: count, instances,
   first index, ...). The GPU can still change them, but usually only the
   instance counts (culling). 1: not known, or no pool has them all. */
static uint64_t indirect_index_bytes(uint64_t ib, int type, uint64_t args, uint32_t n,
                                     uint64_t stride)
{
    if (!cpu_grain_hit(args) || gpu_given(args)) {
        return 1; /* a GPU address: the CPU has other things there, or nothing */
    }
    const uint32_t slot = cpu_place(args, (n - 1) * stride + 12).slot;
    if (!slot || (pool_at(slot)->flags & NVN_POOL_CPU_NO_ACCESS)) {
        return 1;
    }
    uint64_t end = 0;
    for (; n; n--, args += stride) {
        const volatile uint32_t *draw = (const volatile uint32_t *)(uintptr_t)args;
        const uint64_t last = (uint64_t)draw[2] + draw[0];
        end = last > end ? last : end;
    }
    end *= index_size(type);
    return end && cpu_place(ib, end).slot ? end : 1;
}

/* Arguments of one draw or many; the two kinds of draw share a log line. */
static uint64_t indirect_args(uint64_t a, uint64_t n)
{
    static bool noted;
    return game_buf_addr(a, n, "indirect draw's arguments", &noted);
}
CMD(DrawArraysIndirect, (int prim, uint64_t args),
    RECORD(c, OP_DRAW_INDIRECT, RecDrawIndirect, .prim = (uint32_t)prim,
           .indirect = indirect_args(args, 16)))

static void nvnCommandBufferDrawElementsIndirect(O2nNvnCmd *c, int prim, int type, uint64_t ib,
                                                 uint64_t args)
{
    static bool noted;
    RECORD(c, OP_DRAW_IDX_INDIRECT, RecDrawIndirect, .prim = (uint32_t)prim,
           .type = (uint32_t)type,
           .ib = game_idx_addr(ib, indirect_index_bytes(ib, type, args, 1, 20),
                               "indirect draw's index buffer", &noted),
           .indirect = indirect_args(args, 20));
}

/* The bytes of the index buffer at ib that up to `most` draws read; 1 without
   indices. Going by their first 256. */
static uint64_t multi_index_bytes(uint64_t ib, uint32_t type, uint64_t args, uint32_t most,
                                  uint64_t apart)
{
    enum { LOOK = 256, DRAW_SIZE = 20 };
    if (type == ~0u) {
        return 1;
    }
    const uint32_t draws = most ? most : 1;
    return indirect_index_bytes(ib, (int)type, args, draws < LOOK ? draws : LOOK,
                                apart ? apart : DRAW_SIZE);
}

/* type ~0: draws without indices. */
static void multi_draw(O2nNvnCmd *c, int prim, uint32_t type, uint64_t ib, uint64_t args,
                       uint64_t count, int max, int64_t stride)
{
    static bool noted_ib, noted_args, noted_count;
    const uint32_t most = max > 0 ? (uint32_t)max : 0;
    const uint64_t apart = stride > 0 ? (uint64_t)stride : 0;
    /* Field by field: with RECORD all of them would wait on the stack. */
    RecMultiDraw *const r = o2n_nvn_cmd_put(c, OP_MULTI_DRAW_COUNT, sizeof(*r));
    if (r) {
        r->prim = (uint32_t)prim;
        r->type = type;
        r->max = most;
        r->stride = (uint32_t)apart;
        r->ib = game_idx_addr(ib, multi_index_bytes(ib, type, args, most, apart),
                              "multi-draw's index buffer", &noted_ib);
        r->indirect = game_buf_addr(args, 16, "multi-draw's arguments", &noted_args);
        r->count = game_buf_addr(count, 4, "multi-draw's count", &noted_count);
    }
}
CMD(MultiDrawArraysIndirectCount,
    (int prim, uint64_t args, uint64_t count, int max, int64_t stride),
    multi_draw(c, prim, ~0u, 0, args, count, max, stride))
CMD(MultiDrawElementsIndirectCount,
    (int prim, int type, uint64_t ib, uint64_t args, uint64_t count, int max, int64_t stride),
    multi_draw(c, prim, (uint32_t)type, ib, args, count, max, stride))

CMD(DispatchCompute, (int x, int y, int z),
    put3(c, OP_DISPATCH, (uint32_t)x, (uint32_t)y, (uint32_t)z))

static void nvnCommandBufferDispatchComputeIndirect(O2nNvnCmd *c, uint64_t args)
{
    static bool noted;
    RECORD(c, OP_DISPATCH_INDIRECT, RecBuffer, .stage = NVN_STAGE_COMPUTE,
           .addr = game_buf_addr(args, 12, "indirect dispatch's arguments", &noted), .size = 12);
}

/* --- copies ---------------------------------------------------------------------------------------------- */

/* game_buf_addr for n bytes that the GPU will write: they may be where data
   lies that the CPU tiled, or that is watched. */
static uint64_t written_addr(uint64_t a, uint64_t n, const char *what, bool *noted)
{
    const uint64_t gpu = game_buf_addr(a, n, what, noted);
    watch_copied(gpu, n);
    tiled_copied(gpu, n);
    return gpu;
}

static void nvnCommandBufferCopyBufferToBuffer(O2nNvnCmd *c, uint64_t src, uint64_t dst, size_t n,
                                               int flags)
{
    static bool noted[2];
    const uint64_t from = game_buf_addr(src, n, "CopyBufferToBuffer source", &noted[0]);
    const uint64_t to = written_addr(dst, n, "CopyBufferToBuffer destination", &noted[1]);
    RECORD(c, OP_COPY_BUF, RecCopyBuf, .src = from, .dst = to, .size = n,
           .flags = (uint32_t)flags);
}

static void nvnCommandBufferClearBuffer(O2nNvnCmd *c, uint64_t dst, size_t n, uint32_t value)
{
    static bool noted;
    const uint64_t to = written_addr(dst, n, "ClearBuffer destination", &noted);
    RECORD(c, OP_CLEAR_BUF, RecClearBuf, .dst = to, .size = n, .value = value);
}

/* The bytes of a buffer that a copy to or from region r of t covers, with the
   copy strides or packed; 0 if they cannot be told. */
static uint64_t region_bytes(const O2nNvnCmd *c, const NvnTex *t, const NvnCopyRegion *r)
{
    uint32_t bw = 0, bh = 0, block = 0;
    const O2nNvnFormat *f = t && t->magic == NVN_TEX_MAGIC ? o2n_nvn_format(t->format) : NULL;
    if (f) {
        block = o2n_dk_format_block(f->image, &bw, &bh);
    }
    return r ? o2n_copy_extent(r->width, r->height, r->depth, bw, bh, block, c->copy_row,
                               c->copy_image)
             : 0;
}

static void nvnCommandBufferCopyBufferToTexture(O2nNvnCmd *c, uint64_t src, const NvnTex *t,
                                                const NvnView *v, const NvnCopyRegion *region,
                                                int flags)
{
    static bool noted;
    const uint64_t from = game_buf_addr(src, region_bytes(c, t, region),
                                        "CopyBufferToTexture source", &noted);
    tex_gpu_written(t, "a GPU buffer-to-texture copy");
    RECORD(c, OP_COPY_B2T, RecCopyB2T, .src = from, .row = c->copy_row, .image = c->copy_image,
           .dst = target(t, v), .r = *region, .flags = (uint32_t)flags);
}

static void nvnCommandBufferCopyTextureToBuffer(O2nNvnCmd *c, const NvnTex *t, const NvnView *v,
                                                const NvnCopyRegion *region, uint64_t dst,
                                                int flags)
{
    static bool noted;
    const uint64_t n = region_bytes(c, t, region); /* 0: not known, so nothing to look for */
    const uint64_t to = (n ? written_addr : game_buf_addr)(
        dst, n, "CopyTextureToBuffer destination", &noted);
    RECORD(c, OP_COPY_T2B, RecCopyT2B, .src = target(t, v), .r = *region,
           .flags = (uint32_t)flags, .dst = to, .row = c->copy_row, .image = c->copy_image);
}

/* One side of a copy between textures: is it one whole level, *level? */
static bool whole_level(const NvnTex *t, const NvnView *v, const NvnCopyRegion *r,
                        uint32_t *level)
{
    *level = v->set & NVN_VIEW_LEVELS ? v->base_level : 0;
    return !(v->set & NVN_VIEW_FORMAT) && t->width > 0 && t->height > 0 && !r->x && !r->y &&
           (uint32_t)r->width == o2n_ls_side((uint32_t)t->width, *level) &&
           (uint32_t)r->height == o2n_ls_side((uint32_t)t->height, *level);
}

/* Of two textures with the same compressed blocks, one is some levels larger
   than the other (texture_size), and the game copies a whole level to the
   level of the same number: it has to go to the level of the same size
   (o2n/levelshift.h). False: there is none, so no copy. */
static bool level_match(const NvnTex *s, const RecTarget *from, const NvnCopyRegion *sr,
                        const NvnTex *d, RecTarget *to, NvnCopyRegion *dr)
{
    uint32_t level, dst_level, up = 0;
    if (!from->tex || !to->tex || !whole_level(s, &from->view, sr, &level) ||
        !whole_level(d, &to->view, dr, &dst_level) || level != dst_level ||
        sr->depth != dr->depth) {
        return true;
    }
    const uint32_t block = format_block(s->format);
    if (block == 0x11 || block != format_block(d->format)) {
        return true;
    }
    int shift = o2n_level_shift((uint32_t)s->width, (uint32_t)s->height, at_least_one(s->levels),
                                (uint32_t)d->width, (uint32_t)d->height,
                                at_least_one(d->levels), level, &up);
    if (shift == O2N_LS_ASIS) {
        return true;
    }
    if (shift == O2N_LS_DROP) {
        return false;
    }
    to->view.set |= NVN_VIEW_LEVELS;
    to->view.base_level = (uint8_t)(level + up);
    to->view.nlevels = 1;
    dr->width = sr->width;
    dr->height = sr->height;
    tex_skip(d, up);
    return true;
}

/* Records a copy between textures; d is the one it writes. */
static void put_t2t(O2nNvnCmd *c, const NvnTex *d, const RecCopyT2T *copy)
{
    tex_gpu_written(d, "a GPU texture-to-texture copy");
    RecCopyT2T *r = o2n_nvn_cmd_put(c, OP_COPY_T2T, sizeof(*r));
    if (r) {
        *r = *copy;
    }
}

static void nvnCommandBufferCopyTextureToTexture(O2nNvnCmd *c, const NvnTex *s, const NvnView *sv,
                                                 const NvnCopyRegion *sr, const NvnTex *d,
                                                 const NvnView *dv, const NvnCopyRegion *dr,
                                                 int flags)
{
    RecCopyT2T copy = {.src = target(s, sv), .dst = target(d, dv), .sr = *sr, .dr = *dr,
                       .flags = (uint32_t)flags, .mark = REC_T2T_COPY};
    if (level_match(s, &copy.src, sr, d, &copy.dst, &copy.dr)) {
        put_t2t(c, d, &copy);
    }
}

/* The Tiled ones too: on the console they do the same within its tiled
   cache; here it is done after the pass. */
static void nvnCommandBufferDownsampleTextureView(O2nNvnCmd *c, const NvnTex *s, const NvnView *sv,
                                                  const NvnTex *d, const NvnView *dv)
{
    tex_gpu_written(d, "a multisample resolve");
    RECORD(c, OP_RESOLVE, RecResolve, target(s, sv), target(d, dv));
}
CMD(Downsample, (const NvnTex *s, const NvnTex *d),
    nvnCommandBufferDownsampleTextureView(c, s, NULL, d, NULL))

/* Writes into a uniform buffer in order with the draws, in several records if
   it is much: deko3d takes at most 0x7FFC bytes at once. */
static void nvnCommandBufferUpdateUniformBuffer(O2nNvnCmd *c, uint64_t ubo, size_t ubo_size,
                                                int64_t off, size_t n, const void *data)
{
    static bool noted;
    const bool inside = off >= 0 && ubo_size <= 0x10000 && (uint64_t)off <= ubo_size &&
                        n <= ubo_size - (uint64_t)off;
    if (!data || !inside) {
        ONCE("NVN: a uniform buffer of 0x%lx bytes gets an update of 0x%lx bytes at 0x%lx, which "
             "does not lie in it; left out",
             (unsigned long)ubo_size, (unsigned long)n, (unsigned long)off);
        return;
    }
    ubo = game_buf_addr(ubo, ubo_size, "UpdateUniformBuffer's buffer", &noted);
    const uint8_t *src = data;
    uint32_t at = (uint32_t)off, left = (uint32_t)n;
    while (left) {
        const uint32_t k = left < 0x7000 ? left : 0x7000;
        RecUpdateUbo *r = o2n_nvn_cmd_put(c, OP_UPDATE_UBO, sizeof(*r) + k);
        if (!r) {
            return;
        }
        *r = (RecUpdateUbo){.ubo = ubo, .ubo_size = (uint32_t)ubo_size, .off = at, .size = k};
        o2n_memcpy(r->data, src, k);
        src += k;
        at += k;
        left -= k;
    }
}

/* --- barriers, syncs, counters and events ---------------------------------------------------------------- */

CMD(Barrier, (int bits), put1(c, OP_BARRIER, (uint32_t)bits))

/* The condition and flags do not matter here. */
static void nvnCommandBufferFenceSync(O2nNvnCmd *c, NvnSync *s)
{
    const uint32_t slot = sync_slot(s);
    if (put1(c, OP_FENCE, slot) && slot) {
        /* From now on a wait for it has to wait for queued work, as the
           submit of this may be queued (NvnSyncHost). */
        __atomic_store_n(&g_nvn.syncs[slot - 1].cmd_fenced, 1u, __ATOMIC_RELEASE);
        sync_fenced(slot);
    }
}

static void nvnCommandBufferWaitSync(O2nNvnCmd *c, const NvnSync *s)
{
    const uint32_t slot = sync_slot(s);
    if (slot) {
        /* State 3: of a window texture that a queued present will free
           (gpu_present_wait = game). The replay cannot run a present in the
           middle of a submit, so the wait is here. */
        NvnSyncHost *h = &g_nvn.syncs[slot - 1];
        if (__atomic_load_n(&h->state, __ATOMIC_ACQUIRE) == 3) {
            (void)present_sync_wait(h, UINT64_MAX);
        }
    }
    put1(c, OP_WAIT, slot);
}

/* slot 1 instead of 0: reset the counter. */
static void nvnCommandBufferReportCounter(O2nNvnCmd *c, int type, uint64_t a)
{
    static bool noted;
    RECORD(c, OP_COUNTER, RecBuffer, .stage = (uint32_t)type,
           .addr = game_buf_addr(a, 16, "ReportCounter destination", &noted));
}
CMD(ResetCounter, (int type), RECORD(c, OP_COUNTER, RecBuffer, .stage = (uint32_t)type, .slot = 1))

static void nvnCommandBufferReportValue(O2nNvnCmd *c, uint32_t value, uint64_t a)
{
    static bool noted;
    RECORD(c, OP_REPORT_VALUE, RecBuffer, .slot = value,
           .addr = game_buf_addr(a, 4, "ReportValue destination", &noted), .size = 4);
}

/* The GPU address of an event, a word in a pool; 0 if it has none. */
static uint64_t event_gpu(const NvnEvent *e)
{
    const bool made = e && e->magic == NVN_EVENT_MAGIC;
    if (!made) {
        ONCE("NVN: the GPU is to signal or wait for an event that was never initialized; left "
             "out");
        return 0;
    }
    uint64_t gpu = pool_addr(e->pool, e->off, 4, NVN_RANGE_DATA);
    if (!gpu) {
        ONCE("NVN: the GPU does not see the memory of an event: nothing signals it and nothing "
             "waits for it");
    }
    return gpu;
}

/* Records what the GPU does with an event; r has all but its address. */
static void put_event(O2nNvnCmd *c, const NvnEvent *e, RecEvent r)
{
    r.gpu = event_gpu(e);
    if (r.gpu) {
        RECORD(c, OP_EVENT, RecEvent, r.gpu, r.wait, r.mode, r.loc, r.value);
    }
}

static void nvnCommandBufferSignalEvent(O2nNvnCmd *c, const NvnEvent *e, int mode, int where,
                                        int flags, uint32_t value)
{
    put_event(c, e, (RecEvent){.mode = (uint32_t)mode, .loc = (uint32_t)where, .value = value});
}

/* With the game's mode: 0 is this very value and not "this or later", as on
   the Switch 2 (GPFIFO acquire 0x1001). A game may set its events to
   0xFFFFFFFF each frame before it counts 0, 1, 2 from one queue to another:
   the last frame's values must not do. */
static void nvnCommandBufferWaitEvent(O2nNvnCmd *c, const NvnEvent *e, int mode, uint32_t value)
{
    put_event(c, e, (RecEvent){.wait = 1, .mode = (uint32_t)mode, .value = value});
}

/* --- device, queue and pool: the rest ---------------------------------------------------------- */

static uint64_t nvnDeviceGetTexelFetchHandle(const NvnDev *d, int id)
{
    return (uint32_t)id;
}

/* nvnDeviceGetTextureHandle in two halves; the texture's is the same as the
   texel fetch handle. */
static uint64_t nvnDeviceGetSeparateSamplerHandle(const NvnDev *d, int id)
{
    return (uint64_t)(uint32_t)id << 20;
}

/* The CPU cannot read the GPU's timer here, so this is its own clock, which
   may have another start. */
static uint64_t nvnDeviceGetCurrentTimestampInNanoseconds(const NvnDev *d)
{
    return armTicksToNs(armGetSystemTick());
}

/* data: an NVNcounterData, the counter and then the timestamp. That is in ns
   already, unless gpu_timestamps = raw: then it counts at 614.4 MHz. */
static uint64_t nvnDeviceGetTimestampInNanoseconds(const NvnDev *d, const uint64_t *data)
{
    if (!data) {
        return 0;
    }
    const uint64_t t = data[1];
    if (o2n_nvn_ts_mode() != O2N_TS_RAW) {
        return t;
    }
    return t / 384 * 625 + t % 384 * 625 / 384; /* in two parts: no overflow */
}

static void nvnDeviceInstallDebugCallback(NvnDev *d)
{
    NOTE_ONCE("NVN: the game gave a callback for debug messages; the runtime has none to send");
}

static void nvnDeviceWalkDebugDatabase(const NvnDev *d)
{
    NOTE_ONCE("NVN: WalkDebugDatabase: the runtime keeps no such database, so the game's callback "
              "gets nothing");
}

static int nvnDeviceGenerateDebugDomainId(const NvnDev *d, const char *name)
{
    static int ids;
    return COUNT(ids, 1);
}

static bool nvnDeviceIsExternalDebuggerAttached(const NvnDev *d)
{
    return false;
}

/* All of nvnDeviceRegisterFastClear*. */
static bool fast_clear_none(NvnDev *d)
{
    NOTE_ONCE("NVN: RegisterFastClear* does nothing here; clears work with every value anyway");
    return false;
}

/* NVNqueueGetErrorResult: 0 none, 1 an unknown GPU error. info is left as it
   is, as its layout is not known. */
static int nvnQueueGetError(NvnQueue *q, void *info)
{
    const uint32_t slot = queue_slot(q);
    return slot && __atomic_load_n(&g_nvn.queues[slot - 1].in_error, __ATOMIC_ACQUIRE);
}

/* nvnQueueGetTotal{Command,Compute,Control}MemoryUsed. */
static size_t queue_memory_used(NvnQueue *q)
{
    NOTE_ONCE("NVN: the game asks how much memory a queue uses: it gets 0, as the runtime's "
              "command rings are not the game's");
    return 0;
}

/* Maps parts of memory pools into a virtual one. The service thread does it
   (nvn_vpool.c), some requests at a time; at the first that fails this stops,
   and those before it stay mapped. */
static bool nvnMemoryPoolMapVirtual(NvnPool *p, int n, const NvnMapRequest *req)
{
    FIRST("nvnMemoryPoolMapVirtual");
    const bool mappable = pool_host(p) && (p->flags & NVN_POOL_VIRTUAL);
    if (!mappable || n < 0 || (n && !req)) {
        ONCE("NVN: MapVirtual with %d requests on pool %u (flags 0x%x): it needs a virtual memory "
             "pool and a list; nothing is mapped",
             n, p ? p->slot : 0, p ? p->flags : 0);
        return false;
    }
    NvnVmapReq some[16];
    uint32_t have = 0;
    for (int i = 0; i < n; i++) {
        const NvnPool *phys = req[i].phys; /* NULL: unmap */
        if (phys && !pool_host(phys)) {
            ONCE("NVN: MapVirtual: there is no memory pool in request %d, so it fails", i);
            return false;
        }
        some[have++] = (NvnVmapReq){.pslot = phys ? phys->slot : 0,
                                    .storage_class = req[i].storage_class,
                                    .poff = req[i].poff,
                                    .voff = req[i].voff,
                                    .size = req[i].size};
        if (have == sizeof(some) / sizeof(some[0]) || i == n - 1) {
            NvnCall c = {.op = NC_VMAP, .a = {p->slot, have}, .p = {some}};
            if (rpc(&c)) {
                return false;
            }
            have = 0;
        }
    }
    return true;
}

/* --- events: a word in a pool that the CPU and the GPU signal and read --------------------------- */

static bool nvnEventInitialize(NvnEvent *e, const NvnEventBuilder *b)
{
    FIRST("nvnEventInitialize");
    const NvnPool *p = b ? b->pool : NULL;
    const bool ok = p && p->magic == NVN_POOL_MAGIC && p->mem && b->off >= 0 &&
                    (uint64_t)b->off + 4 <= p->size;
    *e = (NvnEvent){.pool = ok ? p : NULL, .off = ok ? b->off : 0,
                    .magic = ok ? NVN_EVENT_MAGIC : 0};
    if (!ok) {
        ONCE("NVN: an event needs a word in an initialized pool and got none; it does nothing");
    }
    return ok;
}

static void nvnEventFinalize(NvnEvent *e)
{
    e->magic = 0; /* its word belongs to the game */
}

static uint32_t *event_word(const NvnEvent *e)
{
    return e && e->magic == NVN_EVENT_MAGIC ? (uint32_t *)(void *)(e->pool->mem + e->off) : NULL;
}

static uint32_t nvnEventGetValue(const NvnEvent *e)
{
    const uint32_t *word = event_word(e);
    if (!word) {
        return 0;
    }
    cache_flush(e->pool, e->off, 4); /* what the CPU has cached can be older than the GPU's */
    return __atomic_load_n(word, __ATOMIC_ACQUIRE);
}

/* NVNeventSignalMode 1 adds, 0 writes. What the CPU wrote before has to be
   seen first. */
static void nvnEventSignal(NvnEvent *e, int mode, uint32_t value)
{
    uint32_t *word = event_word(e);
    if (!word) {
        return;
    }
    if (mode == 1) {
        __atomic_fetch_add(word, value, __ATOMIC_RELEASE);
    } else {
        __atomic_store_n(word, value, __ATOMIC_RELEASE);
    }
    cache_flush(e->pool, e->off, 4);
}

/* --- textures: the rest ------------------------------------------------------------------------- */

static void texels_move(const NvnTex *t, const NvnView *v, const NvnCopyRegion *r, uint8_t *data,
                        bool read)
{
    if (read) {
        nvnTextureReadTexels(t, v, r, data);
    } else {
        nvnTextureWriteTexels(t, v, r, data);
    }
}

/* Read/WriteTexels with strides of the game's in its memory: in one go if
   they are what packed data has, else each row of blocks by itself. */
static void texels_strided(const NvnTex *t, const NvnView *v, const NvnCopyRegion *r, uint8_t *data,
                           int64_t row_stride, int64_t image_stride, bool read)
{
    const O2nNvnFormat *f =
        o2n_nvn_format(v && (v->set & NVN_VIEW_FORMAT) ? v->format : t ? t->format : 0);
    uint32_t bw = 1, bh = 1;
    const uint32_t block = f && f->image ? o2n_dk_format_block(f->image, &bw, &bh) : 0;
    if (!data || !block || !r || r->width <= 0 || r->height <= 0) {
        ONCE("NVN: strided texel %s left out: from the region or format its size cannot be told",
             read ? "read" : "write");
        return;
    }
    const uint64_t packed = ((uint64_t)r->width + bw - 1) / bw * block;
    const uint32_t rows = (uint32_t)(((uint64_t)r->height + bh - 1) / bh);
    const uint32_t depth = at_least_one(r->depth);
    const uint64_t row = row_stride > 0 ? (uint64_t)row_stride : packed;
    const uint64_t image = image_stride > 0 ? (uint64_t)image_stride : row * rows;
    if (row == packed && (depth == 1 || image == packed * rows)) {
        texels_move(t, v, r, data, read);
        return;
    }
    for (uint32_t z = 0; z < depth; z++) {
        NvnCopyRegion part = {r->x, r->y, r->z + (int32_t)z, r->width, (int32_t)bh, 1};
        int32_t left = r->height;
        for (uint32_t y = 0; y < rows; y++) {
            part.height = left < (int32_t)bh ? left : (int32_t)bh;
            texels_move(t, v, &part, data + z * image + y * row, read);
            part.y += (int32_t)bh;
            left -= (int32_t)bh;
        }
    }
}

static void nvnTextureReadTexelsStrided(const NvnTex *t, const NvnView *v, const NvnCopyRegion *r,
                                        void *out, int64_t row_stride, int64_t image_stride)
{
    texels_strided(t, v, r, out, row_stride, image_stride, true);
}

static void nvnTextureWriteTexelsStrided(const NvnTex *t, const NvnView *v, const NvnCopyRegion *r,
                                         const void *src, int64_t row_stride, int64_t image_stride)
{
    texels_strided(t, v, r, (uint8_t *)(uintptr_t)src, row_stride, image_stride, false);
}

/* Makes *t one layer of itself; returns how many it had. */
static uint32_t one_layer(NvnTex *t)
{
    uint32_t n;
    switch (t->target) {
    case NVN_TARGET_1D_ARRAY:
        n = (uint32_t)t->height;
        if (n > 1) {
            t->target = NVN_TARGET_1D;
            t->height = 1;
        }
        return n;
    case NVN_TARGET_CUBEMAP:
        n = 6;
        break;
    case NVN_TARGET_2D_ARRAY:
    case NVN_TARGET_CUBEMAP_ARRAY:
    case NVN_TARGET_2D_MULTISAMPLE_ARRAY:
        n = (uint32_t)t->depth;
        break;
    default:
        return 1;
    }
    if (n > 1) {
        t->target = t->samples > 1 ? NVN_TARGET_2D_MULTISAMPLE : NVN_TARGET_2D;
        t->depth = 1;
    }
    return n;
}

/* Where in the storage of texture t the first layer and level of a view
   begin, by deko3d's layout. The level: after as many bytes as a texture of
   only the levels before it takes, which can be off when the block height
   gets smaller between levels. */
static int64_t view_offset(NvnTex t, const NvnView *v)
{
    if (!v || !(v->set & (NVN_VIEW_LEVELS | NVN_VIEW_LAYERS))) {
        return 0; /* the view begins where the texture does */
    }
    ensure_device();
    DkImageLayout l;
    if (!o2n_nvn_layout(&t, &l)) {
        return 0;
    }
    const uint32_t layer = v->set & NVN_VIEW_LAYERS ? v->min_layer : 0;
    const uint32_t target = t.target, layers = one_layer(&t);
    uint64_t begin = 0;
    if (layer && layers <= 1) {
        ONCE("NVN: the game wants layer %u of a texture that is without layers (target %u); it "
             "gets the texture",
             layer, target);
    } else if (layer) {
        begin = dkImageLayoutGetSize(&l) / layers * layer;
    }
    t.levels = v->set & NVN_VIEW_LEVELS ? v->base_level : 0;
    if (t.levels && o2n_nvn_layout(&t, &l)) {
        begin += dkImageLayoutGetSize(&l);
    }
    return (int64_t)begin;
}

static int64_t nvnTextureGetViewOffset(
const NvnTex *t, const NvnView *v)
{
    return t && t->magic == NVN_TEX_MAGIC ? view_offset(*t, v) : 0;
}

/* NVN2, taken to be the same for a builder. */
static int64_t nvnTextureBuilderGetViewOffset(const NvnTexBuilder *b, const NvnView *v)
{
    return view_offset(builder_tex(b), v);
}

/* --- programs and windows: the rest --------------------------------------------------------------- */

static bool nvnProgramSetSubroutineLinkage(NvnProg *p, int n, const void *maps)
{
    ONCE("NVN: linking shader subroutines (%d maps) fails: deko3d does not have them",
         n);
    return false;
}

static void nvnProgramSetSampleShading(NvnProg *p, int s)
{
    if (s) {
        NOTE_ONCE("NVN: the game asked for sample shading %d in one program, which does not exist "
                  "here", s);
    }
}

/* NVN2: SetShaders with more data for each stage. What that is, is not known
   (one line in the log), so it has no effect. */
static bool nvnProgramSetShadersExt(NvnProg *p, int n, const NvnShaderDataExt *stages)
{
    FIRST("nvnProgramSetShadersExt");
    if ((uint32_t)n > NVN_STAGES || (n && !stages)) {
        O2N_ERR("NVN: nvnProgramSetShadersExt needs 0 to %u stages, not %d", NVN_STAGES, n);
        return false;
    }
    NvnShaderData plain[NVN_STAGES];
    for (int i = 0; i < n; i++) {
        const NvnShaderDataExt *const s = &stages[i];
        if (s->ext) {
            const uint64_t *more = s->ext;
            NOTE_ONCE("NVN: the game gives stage %d of a program NVN2's extra data (0x%016lx "
                      "0x%016lx 0x%016lx), which nobody has explained yet; left unused",
                      i, (unsigned long)more[0], (unsigned long)more[1], (unsigned long)more[2]);
        }
        plain[i] = s->sd;
    }
    return nvnProgramSetShaders(p, n, plain);
}

/* NVN2, taken to be what the hungriest stage needs, once it is loaded. */
static size_t nvnProgramGetScratchBytesPerWarp(const NvnProg *p)
{
    const NvnProgHost *h = p && p->magic == NVN_PROG_MAGIC ? nvn_prog_host(p->slot) : NULL;
    uint32_t most = 0;
    if (h && __atomic_load_n(&h->state, __ATOMIC_ACQUIRE) == 1) {
        for (uint32_t i = 0; i < h->n && i < NVN_STAGES; i++) {
            const uint32_t need = h->sh[i] ? h->sh[i]->scratch : 0;
            most = need > most ? need : most;
        }
    }
    return most;
}

/* NVN2's program builder, in the game's memory. Ours is smaller than the
   Switch 2 driver's, which has the device at +8, sample shading at +24, the
   number of shaders at +40 and the pointer to them (NvnShaderData) at +48,
   and then the hashes of debug data (24 bytes a stage, SetShadersExt's data
   to it), ray tracing modules and subroutines, none of which do anything
   here. A game only uses the calls. The shaders are not copied before the
   program is made. */
typedef struct {
    void *dev;
    const NvnShaderData *shaders; /* the game's own array */
    int32_t n;                    /* how many it has */
    int32_t sample_shading;       /* kept for the getter only */
} NvnProgBuilder;
_Static_assert(sizeof(NvnProgBuilder) <= 24, "NVNprogramBuilder");

static void nvnProgramBuilderSetDefaults(NvnProgBuilder *b)
{
    *b = (NvnProgBuilder){0};
    FIRST("nvnProgramBuilderSetDefaults (NVN2)");
}

static void nvnProgramBuilderSetShaders(NvnProgBuilder *b, int n, const NvnShaderData *sd)
{
    b->shaders = sd;
    b->n = n;
}

SETTER(nvnProgramBuilderSetDevice, NvnProgBuilder, void *, dev)
SETTER(nvnProgramBuilderSetSampleShading, NvnProgBuilder, int, sample_shading)
GETTER(nvnProgramBuilderGetDevice, NvnProgBuilder, void *, o->dev)
GETTER(nvnProgramBuilderGetSampleShading, NvnProgBuilder, int, o->sample_shading)
GETTER(nvnProgramBuilderGetShaderCount, NvnProgBuilder, int, o->n)
GETTER(nvnProgramBuilderGetShaders, NvnProgBuilder, const NvnShaderData *, o->shaders)

/* True also for a builder with no shaders: the game sets them later. */
static bool nvnProgramInitializeFromBuilder(NvnProg *p, const NvnProgBuilder *b)
{
    FIRST("nvnProgramInitializeFromBuilder (NVN2)");
    bool made = b && nvnProgramInitialize(p, b->dev);
    if (made && b->n > 0 && b->shaders && !nvnProgramSetShaders(p, b->n, b->shaders)) {
        nvnProgramFinalize(p);
        made = false;
    }
    return made;
}

/* NVN2, taken to be: only the first n textures take turns
   (nvnWindowAcquireTexture). */
static void nvnWindowSetNumActiveTextures(NvnWin *w, int n)
{
    if (win_host(w) && n > 0 && n <= w->ntex) {
        w->nactive = n;
    }
}

/* --- NVN2's DLSS -------------------------------------------------------------------------------
 *
 * There is no DLSS on the Switch 1 GPU, and nvnDeviceGetInteger tells a game
 * so: one that asks uses its own upscaler. But a Switch 2 game may evaluate a
 * network without asking, even in its menus. For it, an evaluation is a copy
 * of the input colour's rectangle onto the output's, scaled and filtered by
 * the 2D engine (as CopyTextureToTexture with NVN_COPY_LINEAR_FILTER), with
 * barriers before and after, as the console's driver orders its network. It
 * uses no depth, motion vectors, jitter, bias mask or history, and is softer
 * than DLSS. The runtime's own upscaler can take its place (scene_upscale).
 *
 * The layouts and the order of arguments are nxnative's (dm/gfx/nvn/hle_nvn.c).
 * All of the objects are in the game's memory: a builder of 0x108 bytes, a
 * network of 0x800 and the parameters. What the network would need of
 * textures and storage is not kept. */
typedef struct {
    int32_t w, h;           /* the output */
    int32_t method, preset; /* how much smaller the input is; which network */
    uint32_t flags;
} NvnDlssBuilder;
_Static_assert(sizeof(NvnDlssBuilder) <= 0x108, "NVNdlssNetworkBuilder");

/* A network: how it was made, and what the log says about it. */
#define NVN_DLSS_MAGIC NVN_MAGIC('O', 'D', 'L', 'S') /* "ODLS" */
typedef struct {
    NvnDlssBuilder b;
    uint32_t magic, serial;
    uint32_t evals; /* recorded so far */
} NvnDlssNet;
_Static_assert(sizeof(NvnDlssNet) <= 0x800, "NVNdlssNetwork");

enum { DLSS_COLOR, DLSS_DEPTH, DLSS_MOTION, DLSS_OUTPUT, DLSS_BIAS, DLSS_EXPOSURE, DLSS_TEX };
typedef struct {
    const NvnTex *tex[DLSS_TEX];
    int32_t iw, ih; /* the input rectangle's size, 0: up to the edge */
    int32_t base[DLSS_TEX][2];
    float mv[2];         /* what turns a motion vector into pixels */
    float jitter[2];     /* of the camera, in pixels */
    float pre_exposure;
    uint32_t reset;      /* a cut: forget the frames before */
} NvnDlssParams;
_Static_assert(sizeof(NvnDlssParams) == 128, "NVNdlssParameters (nxnative's size)");

/* The input's side for an output side: 1/2 with method 0, 1/3 with 1, all of
   it with 2. */
static int32_t dlss_divisor(int32_t method)
{
    return method == 1 ? 3 : method == 2 ? 1 : 2;
}

static int32_t dlss_input(int32_t side, int32_t divisor)
{
    return side > 0 ? (side + divisor - 1) / divisor : 0;
}

static void nvnDlssNetworkBuilderSetDefaults(NvnDlssBuilder *b)
{
    *b = (NvnDlssBuilder){0};
}

static void nvnDlssNetworkBuilderSetOutputResolution(NvnDlssBuilder *b, int w, int h)
{
    b->w = w;
    b->h = h;
}

SETTER(nvnDlssNetworkBuilderSetMethod, NvnDlssBuilder, int, method)
SETTER(nvnDlssNetworkBuilderSetPreset, NvnDlssBuilder, int, preset)
SETTER(nvnDlssNetworkBuilderSetFlags, NvnDlssBuilder, uint32_t, flags)
/* A page, as a game may allocate what this says. */
GETTER(nvnDlssNetworkBuilderGetStorageSize, NvnDlssBuilder, size_t, 0x1000)

static void put_int(int *out, int v)
{
    if (out) {
        *out = v;
    }
}

static void put_size(int *w, int *h, int32_t width, int32_t height)
{
    put_int(w, width);
    put_int(h, height);
}

/* The best size of the input and the smallest and largest that work: a third
   of the output and all of it. A game may only evaluate in between. */
static bool nvnDlssNetworkBuilderGetOptimalSettings(const NvnDlssBuilder *b, int *best_w,
                                                    int *best_h, int *min_w, int *min_h,
                                                    int *max_w, int *max_h, float *sharpness)
{
    const int32_t by = dlss_divisor(b->method), out_w = b->w, out_h = b->h;
    const int32_t w = dlss_input(out_w, by), h = dlss_input(out_h, by);
    const int32_t least_w = dlss_input(out_w, 3), least_h = dlss_input(out_h, 3);
    put_size(best_w, best_h, w, h);
    put_size(min_w, min_h, least_w, least_h);
    put_size(max_w, max_h, out_w, out_h);
    if (sharpness) {
        *sharpness = 0.0f;
    }
    /* The first is the self-test's at the boot. */
    LOG_SOME(4, O2N_INFO,
             "NVN: DLSS: for %dx%d and method %d the game is told to use %dx%d, or from %dx%d to "
             "%dx%d",
             out_w, out_h, b->method, w, h, least_w, least_h, out_w, out_h);
    return true;
}

static bool nvnDlssNetworkInitialize(NvnDlssNet *n, const NvnDlssBuilder *b)
{
    static uint32_t networks;
    *n = (NvnDlssNet){.b = *b, .magic = NVN_DLSS_MAGIC, .serial = COUNT(networks, 1)};
    if (n->serial <= 8) {
        O2N_INFO("NVN: DLSS network %u: output %dx%d, method %d (input 1/%d of it), preset %d, "
                 "flags 0x%x; without DLSS on this GPU it becomes a filtered copy in the new size",
                 n->serial, b->w, b->h, b->method, dlss_divisor(b->method), b->preset, b->flags);
    }
    return true;
}

static void nvnDlssNetworkFinalize(NvnDlssNet *n)
{
    if (!n || n->magic != NVN_DLSS_MAGIC) {
        return;
    }
    n->magic = 0;
    if (n->serial <= 16) {
        O2N_INFO("NVN: DLSS network %u is gone; %u runs of it had been recorded", n->serial,
                 COUNTED(n->evals));
    }
}

/* The size changes nothing: an evaluation goes by the network's own. */
static bool nvnDlssNetworkResize(NvnDlssNet *net, int w, int h)
{
    (void)net;
    NOTE_ONCE("NVN: a DLSS network is set to %dx%d; evaluations still fill the output size it was "
              "made with",
              w, h);
    return true;
}

static void nvnDlssParametersSetDefaults(NvnDlssParams *p)
{
    *p = (NvnDlssParams){.mv = {1.0f, 1.0f}, .pre_exposure = 1.0f};
}

/* A texture of the parameters, and where in it the rectangle starts. */
static void dlss_tex(NvnDlssParams *p, int which, const NvnTex *t, const NvnView *v)
{
    p->tex[which] = t;
    if (v) {
        NOTE_ONCE("NVN: DLSS: the view given with a texture is not looked at, only the texture");
    }
}
#define DLSS_SET_TEX(name, which)                                                                  \
    static void nvnDlssParametersSet##name(NvnDlssParams *p, const NvnTex *t, const NvnView *v)    \
    {                                                                                              \
        dlss_tex(p, which, t, v);                                                                  \
    }
#define DLSS_SET_BASE(name, which)                                                                 \
    static void nvnDlssParametersSet##name##SubrectangleBase(NvnDlssParams *p, int x, int y)       \
    {                                                                                              \
        p->base[which][0] = x;                                                                     \
        p->base[which][1] = y;                                                                     \
    }
DLSS_SET_TEX(InputColor, DLSS_COLOR)
DLSS_SET_TEX(Depth, DLSS_DEPTH)
DLSS_SET_TEX(MotionVectors, DLSS_MOTION)
DLSS_SET_TEX(OutputColor, DLSS_OUTPUT)
DLSS_SET_TEX(BiasCurrentColorMask, DLSS_BIAS)
DLSS_SET_TEX(ExposureTexture, DLSS_EXPOSURE)
DLSS_SET_BASE(InputColor, DLSS_COLOR)
DLSS_SET_BASE(Depth, DLSS_DEPTH)
DLSS_SET_BASE(MotionVector, DLSS_MOTION)
DLSS_SET_BASE(Output, DLSS_OUTPUT)
DLSS_SET_BASE(BiasCurrentColor, DLSS_BIAS)

static void nvnDlssParametersSetJitterOffset(NvnDlssParams *p, float right, float down)
{
    p->jitter[1] = down;
    p->jitter[0] = right;
}

static void nvnDlssParametersSetMotionVectorScale(NvnDlssParams *p, float across, float down)
{
    p->mv[1] = down;
    p->mv[0] = across;
}

static void nvnDlssParametersSetInputSubrectangleSize(NvnDlssParams *p, int width, int height)
{
    p->ih = height;
    p->iw = width;
}

static void nvnDlssParametersSetHistoryReset(NvnDlssParams *p, uint32_t on)
{
    p->reset = nvn_bool(on);
}

SETTER(nvnDlssParametersSetPreExposure, NvnDlssParams, float, pre_exposure)

/* The part of [at, at + n) in a texture's side, n <= 0: up to its end. False
   if that is nothing. */
static bool dlss_side(int32_t side, int32_t at, int32_t n, int32_t *from, int32_t *size)
{
    *from = at < 0 ? 0 : at;
    const int32_t room = side - *from;
    *size = n > 0 && n < room ? n : room;
    return room > 0;
}

static bool dlss_rect(const NvnTex *t, const int32_t base[2], int32_t w, int32_t h,
                      NvnCopyRegion *r)
{
    *r = (NvnCopyRegion){.depth = 1};
    const bool x = dlss_side(t->width, base[0], w, &r->x, &r->width);
    const bool y = dlss_side(t->height, base[1], h, &r->y, &r->height);
    return x && y;
}

/* The network's output side n, or up to the edge of the texture if only a
   texel or two are missing: a game that works it out as the input's size
   times a scale may round down (928 * (1280 / 928) can be 1279). */
static int32_t dlss_output(int32_t side, int32_t at, int32_t n)
{
    const int32_t room = side - (at > 0 ? at : 0);
    return n > 0 && room - n > 0 && room - n <= 2 ? room : n;
}

static bool dlss_tex_ok(const NvnTex *t)
{
    return t && t->magic == NVN_TEX_MAGIC;
}

/* What stands in for an evaluation: where in the input it reads, and where in
   the output it draws. False, with a line, if there is nothing to draw. */
static bool dlss_regions(const NvnDlssNet *n, const NvnDlssParams *p, NvnCopyRegion *from,
                         NvnCopyRegion *to)
{
    const bool network = n && n->magic == NVN_DLSS_MAGIC;
    if (!network || !p || !dlss_tex_ok(p->tex[DLSS_COLOR]) || !dlss_tex_ok(p->tex[DLSS_OUTPUT])) {
        ONCE("NVN: nvnCommandBufferEvaluateDlss needs a network of this runtime, an input colour "
             "and an output texture; one is missing and nothing is drawn");
        return false;
    }
    const NvnTex *const in = p->tex[DLSS_COLOR], *const out = p->tex[DLSS_OUTPUT];
    const int32_t *const in_at = p->base[DLSS_COLOR], *const out_at = p->base[DLSS_OUTPUT];
    const int32_t w = dlss_output(out->width, out_at[0], n->b.w);
    const int32_t h = dlss_output(out->height, out_at[1], n->b.h);
    if (dlss_rect(in, in_at, p->iw, p->ih, from) && dlss_rect(out, out_at, w, h, to)) {
        return true;
    }
    ONCE("NVN: DLSS left out: of the input %dx%d at %d,%d in %dx%d and the output %dx%d at "
         "%d,%d in %dx%d, one goes over its texture's edge",
         p->iw, p->ih, in_at[0], in_at[1], in->width, in->height, n->b.w, n->b.h, out_at[0],
         out_at[1], out->width, out->height);
    return false;
}

/* A line for the first evaluation of each network, and when a size changes,
   which with a dynamic resolution it does within the same textures. */
static void dlss_log(NvnDlssNet *n, const NvnDlssParams *p, const NvnCopyRegion *s,
                     const NvnCopyRegion *d)
{
    static uint32_t lines, last;
    const NvnTex *const in = p->tex[DLSS_COLOR], *const out = p->tex[DLSS_OUTPUT];
    const uint32_t sizes = (uint32_t)s->width * 2654435761u ^ (uint32_t)s->height * 40503u ^
                           (uint32_t)d->width * 97u ^ (uint32_t)d->height ^
                           (uint32_t)in->format << 24;
    const bool same = __atomic_exchange_n(&last, sizes, __ATOMIC_RELAXED) == sizes;
    const uint64_t evals = COUNT(n->evals, 1);
    if ((same && evals != 1) || __atomic_fetch_add(&lines, 1, __ATOMIC_RELAXED) >= 32) {
        return;
    }
    O2N_INFO("NVN: DLSS network %u: in its place a filtered copy of %dx%d at %d,%d of texture %u "
             "(%dx%d, format 0x%x) to %dx%d at %d,%d of texture %u (%dx%d, format 0x%x)%s",
             n->serial, s->width, s->height, s->x, s->y, in->slot, in->width, in->height,
             in->format, d->width, d->height, d->x, d->y, out->slot, out->width, out->height,
             out->format, p->reset ? "; the game starts its history anew" : "");
}

/* The stand-in for a network's evaluation. */
static void nvnCommandBufferEvaluateDlss(O2nNvnCmd *c, NvnDlssNet *n, const NvnDlssParams *p)
{
    /* The mark is for nvn_dk.c dlss_upscale. */
    RecCopyT2T copy = {.flags = NVN_COPY_LINEAR_FILTER, .mark = REC_T2T_DLSS};
    if (!dlss_regions(n, p, &copy.sr, &copy.dr)) {
        return;
    }
    dlss_log(n, p, &copy.sr, &copy.dr);
    copy.src = target(p->tex[DLSS_COLOR], NULL);
    copy.dst = target(p->tex[DLSS_OUTPUT], NULL);
    /* The input was just drawn, and the output is read next. */
    enum { ORDER = NVN_BARRIER_ORDER_FRAGMENTS | NVN_BARRIER_INVALIDATE_TEXTURE };
    nvnCommandBufferBarrier(c, ORDER);
    put_t2t(c, p->tex[DLSS_OUTPUT], &copy);
    nvnCommandBufferBarrier(c, ORDER);
}

/* --- calls that do nothing here -------------------------------------------------------------------
 *
 * NVN2 calls for things the Switch 1 GPU does not have, or of which not even
 * the prototype is known. Each writes one line and returns NVN's failure
 * (FALSE, NULL, 0, 0.0f): 0 in both x0 and v0. As none reads an argument, a
 * wrong guess at its prototype does no harm. For most of these features
 * nvnDeviceGetInteger tells the game that there is no support.
 *
 * The lists make both the functions and their lines in the table below:
 * X(NVN name, what the log says). */

#define NO_RT "this GPU cannot trace rays"
#define LIST_RT(X)                                                                                 \
    X(nvnCommandBufferBindAccelerationStructure, NO_RT)                                            \
    X(nvnCommandBufferBindAccelerationStructures, NO_RT)                                           \
    X(nvnCommandBufferBindAccelerationStructuresDeferred, NO_RT)                                   \
    X(nvnCommandBufferBuildAccelerationStructures, NO_RT)                                          \
    X(nvnCommandBufferCompactAccelerationStructure, NO_RT)                                         \
    X(nvnCommandBufferCopyAccelerationStructure, NO_RT) X(nvnCommandBufferDispatchRays, NO_RT)     \
    X(nvnCommandBufferDispatchRaysIndirect, NO_RT)                                                 \
    X(nvnCommandBufferGetAccelerationStructureVisualizationData, NO_RT)                            \
    X(nvnCommandBufferRelocateAccelerationStructure, NO_RT)                                        \
    X(nvnDeviceCalculateAccelerationStructureMemoryRequirements, NO_RT)                            \
    X(nvnDeviceCompactAccelerationStructure, NO_RT) X(nvnDeviceCopyAccelerationStructure, NO_RT)   \
    X(nvnDeviceRelocateAccelerationStructure, NO_RT)                                               \
    X(nvnProgramBuilderGetMaxCallableRecursionDepth, NO_RT)                                        \
    X(nvnProgramBuilderGetMaxTraceRecursionDepth, NO_RT)                                           \
    X(nvnProgramBuilderGetProgramRayTracingFlags, NO_RT)                                           \
    X(nvnProgramBuilderGetRayTracingModuleCount, NO_RT)                                            \
    X(nvnProgramBuilderGetRayTracingModuleData, NO_RT)                                             \
    X(nvnProgramBuilderSetMaxCallableRecursionDepth, NO_RT)                                        \
    X(nvnProgramBuilderSetMaxTraceRecursionDepth, NO_RT)                                           \
    X(nvnProgramBuilderSetProgramRayTracingFlags, NO_RT)                                           \
    X(nvnProgramBuilderSetRayTracingModules, NO_RT) X(nvnProgramGetShaderGroupHandle, NO_RT)       \
    X(nvnQueueGetTotalRayTracingMemoryUsed, NO_RT)
#define NO_MESH "this GPU cannot run mesh shaders"
#define LIST_MESH(X)                                                                               \
    X(nvnCommandBufferDrawMeshTasks, NO_MESH) X(nvnCommandBufferDrawMeshTasks3D, NO_MESH)          \
    X(nvnCommandBufferDrawMeshTasks3DIndirect, NO_MESH)                                            \
    X(nvnCommandBufferDrawMeshTasksIndirect, NO_MESH)                                              \
    X(nvnCommandBufferMultiDrawMeshTasks3DIndirect, NO_MESH)                                       \
    X(nvnCommandBufferMultiDrawMeshTasks3DIndirectCount, NO_MESH)                                  \
    X(nvnCommandBufferMultiDrawMeshTasksIndirect, NO_MESH)                                         \
    X(nvnCommandBufferMultiDrawMeshTasksIndirectCount, NO_MESH)
#define NO_DLSS "no DLSS on the Switch 1 GPU"
#define LIST_DLSS(X)                                                                               \
    X(nvnDlssNetworkBuilderGetDevice, NO_DLSS) X(nvnDlssNetworkBuilderGetFlags, NO_DLSS)           \
    X(nvnDlssNetworkBuilderGetMaxEvaluationEntries, NO_DLSS)                                       \
    X(nvnDlssNetworkBuilderGetMemory, NO_DLSS) X(nvnDlssNetworkBuilderGetMemorySize, NO_DLSS)      \
    X(nvnDlssNetworkBuilderGetMethod, NO_DLSS)                                                     \
    X(nvnDlssNetworkBuilderGetOutputResolution, NO_DLSS)                                           \
    X(nvnDlssNetworkBuilderGetPreset, NO_DLSS) X(nvnDlssNetworkBuilderGetTextureIDs, NO_DLSS)      \
    X(nvnDlssNetworkBuilderGetTexturePool, NO_DLSS)                                                \
    X(nvnDlssParametersGetBiasCurrentColorSubrectangleBase, NO_DLSS)                               \
    X(nvnDlssParametersGetDepthSubrectangleBase, NO_DLSS)                                          \
    X(nvnDlssParametersGetEvaluationIndex, NO_DLSS) X(nvnDlssParametersGetHistoryReset, NO_DLSS)   \
    X(nvnDlssParametersGetInputColorSubrectangleBase, NO_DLSS)                                     \
    X(nvnDlssParametersGetInputSubrectangleSize, NO_DLSS)                                          \
    X(nvnDlssParametersGetJitterOffset, NO_DLSS)                                                   \
    X(nvnDlssParametersGetMotionVectorScale, NO_DLSS)                                              \
    X(nvnDlssParametersGetMotionVectorSubrectangleBase, NO_DLSS)                                   \
    X(nvnDlssParametersGetOutputSubrectangleBase, NO_DLSS)                                         \
    X(nvnDlssParametersGetPreExposure, NO_DLSS)
#define NO_TILES "this GPU has neither dirty tile maps nor colour reduction"
#define LIST_TILES(X)                                                                              \
    X(nvnCommandBufferComputeDirtyTileMap, NO_TILES)                                               \
    X(nvnCommandBufferComputeDirtyTileMapEx, NO_TILES)                                             \
    X(nvnCommandBufferOverrideSubtileSize, NO_TILES)                                               \
    X(nvnCommandBufferSetColorReductionEnable, NO_TILES)                                           \
    X(nvnCommandBufferSetColorReductionThresholds, NO_TILES)                                       \
    X(nvnDirtyTileMapParametersGetConstantColorTable, NO_TILES)                                    \
    X(nvnDirtyTileMapParametersGetDepthStencilMask, NO_TILES)                                      \
    X(nvnDirtyTileMapParametersGetExpandFootprint, NO_TILES)                                       \
    X(nvnDirtyTileMapParametersGetInputs, NO_TILES)                                                \
    X(nvnDirtyTileMapParametersGetOutputs, NO_TILES)                                               \
    X(nvnDirtyTileMapParametersGetTexture, NO_TILES)                                               \
    X(nvnDirtyTileMapParametersSetConstantColorTable, NO_TILES)                                    \
    X(nvnDirtyTileMapParametersSetDefaults, NO_TILES)                                              \
    X(nvnDirtyTileMapParametersSetDepthStencilMask, NO_TILES)                                      \
    X(nvnDirtyTileMapParametersSetExpandFootprint, NO_TILES)                                       \
    X(nvnDirtyTileMapParametersSetInputs, NO_TILES)                                                \
    X(nvnDirtyTileMapParametersSetOutputs, NO_TILES)                                               \
    X(nvnDirtyTileMapParametersSetTexture, NO_TILES) X(nvnProgramGetSubtileSize, NO_TILES)
#define NO_RATE "this GPU shades at one rate only"
#define LIST_RATE(X)                                                                               \
    X(nvnCommandBufferBindShadingRateImage, NO_RATE)                                               \
    X(nvnCommandBufferSetShadingRatePaletteMode, NO_RATE)                                          \
    X(nvnCommandBufferShadingRateImagePalette, NO_RATE)
#define NO_HDR "the picture is SDR, there is no HDR to set"
#define LIST_HDR(X)                                                                                \
    X(nvnWindowBuilderGetHdrContentMetadata, NO_HDR)                                               \
    X(nvnWindowBuilderGetHdrDisplayMetadata, NO_HDR)                                               \
    X(nvnWindowBuilderSetHdrContentMetadata, NO_HDR)                                               \
    X(nvnWindowBuilderSetHdrDisplayMetadata, NO_HDR) X(nvnWindowGetHdrContentMetadata, NO_HDR)     \
    X(nvnWindowGetHdrDisplayMetadata, NO_HDR) X(nvnWindowSetHdrContentMetadata, NO_HDR)            \
    X(nvnWindowSetHdrDisplayMetadata, NO_HDR)
#define NO_GPUCMD "commands made by the GPU and device messages do not exist here"
#define LIST_GPUCMD(X)                                                                             \
    X(nvnCommandBufferBeginDeviceCommands, NO_GPUCMD)                                              \
    X(nvnCommandBufferBindDeviceMessageBuffer, NO_GPUCMD)                                          \
    X(nvnCommandBufferBindDeviceMessageBufferDeferred, NO_GPUCMD)                                  \
    X(nvnCommandBufferEndDeviceCommands, NO_GPUCMD)                                                \
    X(nvnCommandBufferResetDeviceMessageBuffer, NO_GPUCMD)                                         \
    X(nvnCommandBufferResetDeviceMessageBufferDeferred, NO_GPUCMD)                                 \
    X(nvnCommandBufferSubmitDeviceCommands, NO_GPUCMD)                                             \
    X(nvnDeviceCommandBufferGetHandle, NO_GPUCMD)                                                  \
    X(nvnDeviceCommandBufferSetCommandMemorySize, NO_GPUCMD)                                       \
    X(nvnDeviceCommandBufferSetComputeMemorySize, NO_GPUCMD)                                       \
    X(nvnDeviceCommandBufferSetDefaults, NO_GPUCMD) X(nvnDeviceCommandBufferSetDevice, NO_GPUCMD)  \
    X(nvnDeviceCommandBufferSetStorage, NO_GPUCMD)                                                 \
    X(nvnDeviceGetCommandHandleMemorySize, NO_GPUCMD)                                              \
    X(nvnDeviceMessageBufferBeginMessages, NO_GPUCMD)                                              \
    X(nvnDeviceMessageBufferEndMessages, NO_GPUCMD)                                                \
    X(nvnDeviceMessageBufferGetNextMessage, NO_GPUCMD) X(nvnDeviceMessageBufferReset, NO_GPUCMD)   \
    X(nvnDeviceMessageBufferSetDefaults, NO_GPUCMD) X(nvnDeviceMessageBufferSetDevice, NO_GPUCMD)  \
    X(nvnDeviceMessageBufferSetStorage, NO_GPUCMD)                                                 \
    X(nvnProgramGetDeviceComputeMemorySize, NO_GPUCMD)
#define NO_GL "no OpenGL interop here"
#define LIST_GL(X)                                                                                 \
    X(nvnSyncCreateGLSync, NO_GL) X(nvnSyncInitializeFromFencedGLSync, NO_GL)
#define NO_SUBR "shader subroutines do not exist here"
#define LIST_SUBR(X)                                                                               \
    X(nvnProgramBuilderGetSubroutineLinkage, NO_SUBR)                                              \
    X(nvnProgramBuilderGetSubroutineLinkageCount, NO_SUBR)                                         \
    X(nvnProgramBuilderSetSubroutineLinkage, NO_SUBR)
#define NO_UNKNOWN "a call of the Switch 2 with arguments nobody has worked out"
#define LIST_UNKNOWN(X)                                                                            \
    X(nvnCommandBufferEnableExclusiveScissor, NO_UNKNOWN)                                          \
    X(nvnCommandBufferSetConservativeRasterMode, NO_UNKNOWN)                                       \
    X(nvnCommandBufferSetExclusiveScissor, NO_UNKNOWN)                                             \
    X(nvnCommandBufferSetExclusiveScissors, NO_UNKNOWN)                                            \
    X(nvnCommandBufferSetFloatBlendClamp, NO_UNKNOWN)                                              \
    X(nvnCommandBufferSetRepresentativeFragmentTest, NO_UNKNOWN)                                   \
    X(nvnCommandBufferSetZCullZF32CompressionEnable, NO_UNKNOWN)                                   \
    X(nvnDeviceGetUniformBufferHandle, NO_UNKNOWN)                                                 \
    X(nvnDeviceRegisterFastClearColoriIndex, NO_UNKNOWN)                                           \
    X(nvnDeviceRegisterFastClearColorIndex, NO_UNKNOWN)                                            \
    X(nvnDeviceRegisterFastClearColoruiIndex, NO_UNKNOWN)                                          \
    X(nvnDeviceRegisterFastClearDepthIndex, NO_UNKNOWN)                                            \
    X(nvnDeviceRegisterFastClearStencilIndex, NO_UNKNOWN)                                          \
    X(nvnEventBuilderGetStorage, NO_UNKNOWN) X(nvnMultisampleStateGetSampleLocations, NO_UNKNOWN)  \
    X(nvnProgramBuilderGetDebugDataHashes, NO_UNKNOWN)
#define NOT_HERE(X)                                                                                \
    LIST_RT(X) LIST_MESH(X) LIST_DLSS(X) LIST_TILES(X) LIST_RATE(X) LIST_HDR(X) LIST_GPUCMD(X)     \
    LIST_GL(X) LIST_SUBR(X) LIST_UNKNOWN(X)

/* Others where nothing is just right: they only say how to schedule work,
   which the Switch 1 GPU does in order, give zcull a stencil test to cull by
   (command buffer, compare function, reference, mask), which would drop
   nothing that is visible, or switch the overlay of a DLSS that is not there.
   A note for these, and no result. */
#define IS_HINT "tells a Switch 2 how to schedule; here work runs in the order it comes"
#define IS_OVERLAY "switches an overlay that shows how DLSS works, and there is none here"
#define IS_ZCULL "helps zcull with stencil; without it the picture does not change"
#define NOT_NEEDED(X)                                                                              \
    X(nvnCommandBufferSetComputeOverlapMode, IS_HINT)                                              \
    X(nvnCommandBufferSetComputeWorkloadPriority, IS_HINT)                                         \
    X(nvnCommandBufferSetGraphicsWorkloadPriority, IS_HINT)                                        \
    X(nvnCommandBufferSetResourceOccupancy, IS_HINT)                                               \
    X(nvnCommandBufferSetStencilCullCriteria, IS_ZCULL)                                            \
    X(nvnDlssParametersSetOverlayDebugLayer, IS_OVERLAY)                                           \
    X(nvnDlssParametersSetOverlayFullScreen, IS_OVERLAY)                                           \
    X(nvnDlssParametersSetOverlayJitterDebug, IS_OVERLAY)                                          \
    X(nvnDlssParametersSetOverlayShowNans, IS_OVERLAY)

#define NOT_HERE_FN(name, why)                                                                     \
    static uint64_t name(void)                                                                     \
    {                                                                                              \
        ONCE("NVN: " #name ": " why "; it does nothing here");                                     \
        __asm__ volatile("movi v0.2d, #0" ::: "v0");                                               \
        return 0;                                                                                  \
    }
#define NOT_NEEDED_FN(name, why)                                                                   \
    static void name(void)                                                                         \
    {                                                                                              \
        NOTE_ONCE("NVN: " #name ": " why "; nothing to do here");                                  \
    }
NOT_HERE(NOT_HERE_FN)
NOT_NEEDED(NOT_NEEDED_FN)

/* And those that need not even be mentioned: debug names, groups, markers and
   checkpoints; the tiled cache, which deko3d never turns on; zcull data to
   save, of which deko3d has none; scratch memory, which its queue owns; and
   what the stand-in for DLSS has no use for. */
static void quiet(void)
{
}

/* --- the table ------------------------------------------------------------------------------------- */

/* Every NVN function above by its name. FN: under its own. AS: one
   that does what several NVN functions should, as their arguments only differ
   in what a pointer is to, or do not matter. */
#define FN(name) {#name, (void *)&name}
#define AS(name, fn) {#name, (void *)&fn}
#define QUIET(name) AS(name, quiet)
#define LISTED(name, why) FN(name),

static const struct {
    const char *name;
    void *fn;
} g_entries[] = {
    FN(nvnDeviceBuilderSetDefaults), FN(nvnDeviceBuilderSetFlags),
    FN(nvnDeviceInitialize), FN(nvnDeviceFinalize), FN(nvnDeviceGetInteger),
    FN(nvnDeviceSetWindowOriginMode), FN(nvnDeviceSetDepthMode), FN(nvnDeviceGetTextureHandle),
    FN(nvnDeviceGetImageHandle), FN(nvnDeviceFinalizeCommandHandle),
    FN(nvnDeviceGenerateDebugDomainId), FN(nvnDeviceGetCurrentTimestampInNanoseconds),
    FN(nvnDeviceGetSeparateSamplerHandle), FN(nvnDeviceGetTexelFetchHandle),
    FN(nvnDeviceGetTimestampInNanoseconds), FN(nvnDeviceInstallDebugCallback),
    FN(nvnDeviceIsExternalDebuggerAttached), FN(nvnDeviceWalkDebugDatabase),
    FN(nvnQueueBuilderSetDefaults), FN(nvnQueueBuilderSetDevice), FN(nvnQueueBuilderSetFlags),
    FN(nvnQueueBuilderSetCommandMemorySize), FN(nvnQueueBuilderSetComputeMemorySize),
    FN(nvnQueueBuilderSetControlMemorySize), FN(nvnQueueBuilderSetCommandFlushThreshold),
    FN(nvnQueueBuilderSetPrimaryQueue),
    FN(nvnQueueInitialize), FN(nvnQueueFinalize), FN(nvnQueueSubmitCommands), FN(nvnQueueFlush),
    FN(nvnQueueFinish), FN(nvnQueueFenceSync), FN(nvnQueueWaitSync), FN(nvnQueuePresentTexture),
    FN(nvnQueueGetError),
    FN(nvnSyncInitialize), FN(nvnSyncFinalize), FN(nvnSyncWait),
    FN(nvnEventFinalize), FN(nvnEventGetValue), FN(nvnEventInitialize), FN(nvnEventSignal),
    FN(nvnMemoryPoolBuilderSetDefaults), FN(nvnMemoryPoolBuilderSetDevice),
    FN(nvnMemoryPoolBuilderSetFlags), FN(nvnMemoryPoolBuilderSetStorage),
    FN(nvnMemoryPoolInitialize), FN(nvnMemoryPoolFinalize), FN(nvnMemoryPoolMap),
    FN(nvnMemoryPoolFlushMappedRange), FN(nvnMemoryPoolInvalidateMappedRange),
    FN(nvnMemoryPoolGetBufferAddress), FN(nvnMemoryPoolGetFlags), FN(nvnMemoryPoolMapVirtual),
    FN(nvnBufferBuilderSetDefaults), FN(nvnBufferBuilderSetDevice), FN(nvnBufferBuilderSetStorage),
    FN(nvnBufferInitialize), FN(nvnBufferFinalize), FN(nvnBufferGetAddress),
    FN(nvnBufferGetMemoryPool), FN(nvnBufferGetSize), FN(nvnBufferMap),
    FN(nvnBufferFlushMappedRange), FN(nvnBufferInvalidateMappedRange),
    FN(nvnTextureBuilderSetDefaults), FN(nvnTextureBuilderSetDevice), FN(nvnTextureBuilderSetFlags),
    FN(nvnTextureBuilderSetTarget), FN(nvnTextureBuilderSetFormat), FN(nvnTextureBuilderSetWidth),
    FN(nvnTextureBuilderSetHeight), FN(nvnTextureBuilderSetDepth), FN(nvnTextureBuilderSetSize1D),
    FN(nvnTextureBuilderSetSize2D), FN(nvnTextureBuilderSetSize3D), FN(nvnTextureBuilderSetLevels),
    FN(nvnTextureBuilderSetSamples), FN(nvnTextureBuilderSetStride),
    FN(nvnTextureBuilderSetStorage), FN(nvnTextureBuilderSetPackagedTextureLayout),
    FN(nvnTextureBuilderGetWidth), FN(nvnTextureBuilderGetHeight),
    FN(nvnTextureBuilderGetStorageSize), FN(nvnTextureBuilderGetStorageAlignment),
    FN(nvnTextureBuilderGetViewOffset),
    FN(nvnTextureViewSetDefaults), FN(nvnTextureViewSetLevels), FN(nvnTextureViewSetLayers),
    FN(nvnTextureViewSetFormat), FN(nvnTextureViewSetTarget), FN(nvnTextureViewSetSwizzle),
    FN(nvnTextureViewSetDepthStencilMode),
    FN(nvnTexturePoolInitialize), FN(nvnTexturePoolFinalize), FN(nvnTexturePoolGetMemoryPool),
    FN(nvnTexturePoolGetMemoryOffset), FN(nvnTexturePoolGetSize), FN(nvnTexturePoolRegisterTexture),
    FN(nvnTexturePoolRegisterImage),
    FN(nvnTextureInitialize), FN(nvnTextureFinalize), FN(nvnTextureGetWidth),
    FN(nvnTextureGetHeight), FN(nvnTextureGetFormat), FN(nvnTextureGetFlags),
    FN(nvnTextureGetTarget), FN(nvnTextureGetStorageSize), FN(nvnTextureWriteTexels),
    FN(nvnTextureReadTexels), FN(nvnTextureFlushTexels), FN(nvnTextureInvalidateTexels),
    FN(nvnTextureGetViewOffset), FN(nvnTextureReadTexelsStrided), FN(nvnTextureWriteTexelsStrided),
    FN(nvnSamplerPoolInitialize), FN(nvnSamplerPoolRegisterSampler),
    FN(nvnSamplerPoolRegisterSamplerBuilder),
    FN(nvnSamplerBuilderSetDevice), FN(nvnSamplerBuilderSetMinMagFilter),
    FN(nvnSamplerBuilderSetWrapMode), FN(nvnSamplerBuilderSetLodClamp),
    FN(nvnSamplerBuilderSetLodBias), FN(nvnSamplerBuilderSetCompare),
    FN(nvnSamplerBuilderSetBorderColor), FN(nvnSamplerBuilderSetMaxAnisotropy),
    FN(nvnSamplerBuilderSetReductionFilter),
    FN(nvnSamplerInitialize), FN(nvnSamplerFinalize),
    FN(nvnProgramBuilderGetDevice), FN(nvnProgramBuilderGetSampleShading),
    FN(nvnProgramBuilderGetShaderCount), FN(nvnProgramBuilderGetShaders),
    FN(nvnProgramBuilderSetDefaults), FN(nvnProgramBuilderSetDevice),
    FN(nvnProgramBuilderSetSampleShading), FN(nvnProgramBuilderSetShaders),
    FN(nvnProgramInitialize), FN(nvnProgramSetShaders), FN(nvnProgramFinalize),
    FN(nvnProgramGetScratchBytesPerWarp), FN(nvnProgramInitializeFromBuilder),
    FN(nvnProgramSetSampleShading), FN(nvnProgramSetShadersExt), FN(nvnProgramSetSubroutineLinkage),
    FN(nvnWindowBuilderSetDefaults), FN(nvnWindowBuilderSetDevice),
    FN(nvnWindowBuilderSetNativeWindow), FN(nvnWindowBuilderSetPresentInterval),
    FN(nvnWindowBuilderSetTextures),
    FN(nvnWindowInitialize), FN(nvnWindowFinalize), FN(nvnWindowAcquireTexture),
    FN(nvnWindowGetPresentInterval), FN(nvnWindowSetPresentInterval), FN(nvnWindowSetCrop),
    FN(nvnWindowSetNumActiveTextures),
    FN(nvnDlssNetworkBuilderGetOptimalSettings), FN(nvnDlssNetworkBuilderGetStorageSize),
    FN(nvnDlssNetworkBuilderSetDefaults), FN(nvnDlssNetworkBuilderSetFlags),
    FN(nvnDlssNetworkBuilderSetMethod), FN(nvnDlssNetworkBuilderSetOutputResolution),
    FN(nvnDlssNetworkBuilderSetPreset),
    FN(nvnDlssNetworkFinalize), FN(nvnDlssNetworkInitialize), FN(nvnDlssNetworkResize),
    FN(nvnDlssParametersSetBiasCurrentColorMask),
    FN(nvnDlssParametersSetBiasCurrentColorSubrectangleBase), FN(nvnDlssParametersSetDefaults),
    FN(nvnDlssParametersSetDepth), FN(nvnDlssParametersSetDepthSubrectangleBase),
    FN(nvnDlssParametersSetExposureTexture), FN(nvnDlssParametersSetHistoryReset),
    FN(nvnDlssParametersSetInputColor), FN(nvnDlssParametersSetInputColorSubrectangleBase),
    FN(nvnDlssParametersSetInputSubrectangleSize), FN(nvnDlssParametersSetJitterOffset),
    FN(nvnDlssParametersSetMotionVectors), FN(nvnDlssParametersSetMotionVectorScale),
    FN(nvnDlssParametersSetMotionVectorSubrectangleBase), FN(nvnDlssParametersSetOutputColor),
    FN(nvnDlssParametersSetOutputSubrectangleBase), FN(nvnDlssParametersSetPreExposure),
    FN(nvnCommandBufferInitialize), FN(nvnCommandBufferFinalize),
    FN(nvnCommandBufferSetMemoryCallback), FN(nvnCommandBufferSetMemoryCallbackData),
    FN(nvnCommandBufferAddCommandMemory), FN(nvnCommandBufferAddControlMemory),
    FN(nvnCommandBufferBeginRecording), FN(nvnCommandBufferEndRecording),
    FN(nvnCommandBufferGetCommandMemoryUsed), FN(nvnCommandBufferGetControlMemoryUsed),
    FN(nvnCommandBufferSetRecordingMode), FN(nvnCommandBufferSetCopyRowStride),
    FN(nvnCommandBufferSetCopyImageStride), FN(nvnCommandBufferSetRenderTargets),
    FN(nvnCommandBufferSetViewports), FN(nvnCommandBufferSetViewport),
    FN(nvnCommandBufferSetDepthRanges), FN(nvnCommandBufferSetDepthRange),
    FN(nvnCommandBufferSetScissors), FN(nvnCommandBufferSetScissor), FN(nvnCommandBufferClearColor),
    FN(nvnCommandBufferClearDepthStencil), FN(nvnCommandBufferBindProgram),
    FN(nvnCommandBufferBindUniformBuffer), FN(nvnCommandBufferBindStorageBuffer),
    FN(nvnCommandBufferBindVertexBuffer), FN(nvnCommandBufferBindTexture),
    FN(nvnCommandBufferBindImage), FN(nvnCommandBufferBindVertexAttribState),
    FN(nvnCommandBufferBindVertexStreamState), FN(nvnCommandBufferBindBlendState),
    FN(nvnCommandBufferBindColorState), FN(nvnCommandBufferBindChannelMaskState),
    FN(nvnCommandBufferBindDepthStencilState), FN(nvnCommandBufferBindPolygonState),
    FN(nvnCommandBufferBindMultisampleState), FN(nvnCommandBufferSetTexturePool),
    FN(nvnCommandBufferSetSamplerPool), FN(nvnCommandBufferDrawArrays),
    FN(nvnCommandBufferDrawArraysInstanced), FN(nvnCommandBufferDrawElements),
    FN(nvnCommandBufferDrawElementsBaseVertex), FN(nvnCommandBufferDrawElementsInstanced),
    FN(nvnCommandBufferDrawArraysIndirect), FN(nvnCommandBufferDrawElementsIndirect),
    FN(nvnCommandBufferDispatchCompute), FN(nvnCommandBufferBarrier), FN(nvnCommandBufferFenceSync),
    FN(nvnCommandBufferWaitSync), FN(nvnCommandBufferCopyBufferToBuffer),
    FN(nvnCommandBufferCopyBufferToTexture), FN(nvnCommandBufferCopyTextureToTexture),
    FN(nvnCommandBufferCopyTextureToBuffer), FN(nvnCommandBufferSetPrimitiveRestart),
    FN(nvnCommandBufferSetPatchSize), FN(nvnCommandBufferSetRasterizerDiscard),
    FN(nvnCommandBufferSetPolygonOffsetClamp), FN(nvnCommandBufferSetDepthBounds),
    FN(nvnCommandBufferSetStencilMask), FN(nvnCommandBufferSetStencilRef),
    FN(nvnCommandBufferSetStencilValueMask), FN(nvnCommandBufferReportCounter),
    FN(nvnCommandBufferResetCounter), FN(nvnCommandBufferBeginTransformFeedback),
    FN(nvnCommandBufferEndTransformFeedback), FN(nvnCommandBufferBindTransformFeedbackBuffer),
    FN(nvnCommandBufferDrawTransformFeedback), FN(nvnCommandBufferBindCoverageModulationTable),
    FN(nvnCommandBufferBindImages), FN(nvnCommandBufferBindSeparateSampler),
    FN(nvnCommandBufferBindSeparateSamplers), FN(nvnCommandBufferBindSeparateTexture),
    FN(nvnCommandBufferBindSeparateTextures), FN(nvnCommandBufferBindStorageBuffers),
    FN(nvnCommandBufferBindTextures), FN(nvnCommandBufferBindUniformBuffers),
    FN(nvnCommandBufferBindVertexBuffers), FN(nvnCommandBufferCallCommands),
    FN(nvnCommandBufferClearBuffer), FN(nvnCommandBufferClearTexture),
    FN(nvnCommandBufferCopyCommands), FN(nvnCommandBufferDiscardColor),
    FN(nvnCommandBufferDiscardDepthStencil), FN(nvnCommandBufferDispatchComputeIndirect),
    FN(nvnCommandBufferDownsample), FN(nvnCommandBufferDownsampleTextureView),
    FN(nvnCommandBufferDrawTexture), FN(nvnCommandBufferGetCommandMemoryFree),
    FN(nvnCommandBufferGetCommandMemorySize), FN(nvnCommandBufferGetControlMemoryFree),
    FN(nvnCommandBufferGetControlMemorySize), FN(nvnCommandBufferGetCopyImageStride),
    FN(nvnCommandBufferGetCopyRowStride), FN(nvnCommandBufferGetMemoryCallback),
    FN(nvnCommandBufferGetMemoryCallbackData), FN(nvnCommandBufferIsRecording),
    FN(nvnCommandBufferMultiDrawArraysIndirectCount),
    FN(nvnCommandBufferMultiDrawElementsIndirectCount), FN(nvnCommandBufferPauseTransformFeedback),
    FN(nvnCommandBufferReportValue), FN(nvnCommandBufferResolveDepthBuffer),
    FN(nvnCommandBufferResumeTransformFeedback), FN(nvnCommandBufferSetAlphaRef),
    FN(nvnCommandBufferSetBlendColor), FN(nvnCommandBufferSetCommandMemoryCallbackEnabled),
    FN(nvnCommandBufferSetComputeEnable), FN(nvnCommandBufferSetComputeEnableConditional),
    FN(nvnCommandBufferSetConservativeRasterDilate),
    FN(nvnCommandBufferSetConservativeRasterEnable),
    FN(nvnCommandBufferSetControlMemoryCallbackEnabled), FN(nvnCommandBufferSetCopyEnable),
    FN(nvnCommandBufferSetDepthClamp), FN(nvnCommandBufferSetInnerTessellationLevels),
    FN(nvnCommandBufferSetLineWidth), FN(nvnCommandBufferSetOuterTessellationLevels),
    FN(nvnCommandBufferSetPointSize), FN(nvnCommandBufferSetProgramSubroutines),
    FN(nvnCommandBufferSetRenderEnable), FN(nvnCommandBufferSetRenderEnableConditional),
    FN(nvnCommandBufferSetSampleMask), FN(nvnCommandBufferSetSubpixelPrecisionBias),
    FN(nvnCommandBufferSetViewportSwizzles), FN(nvnCommandBufferSignalEvent),
    FN(nvnCommandBufferUpdateUniformBuffer), FN(nvnCommandBufferWaitEvent),
    FN(nvnCommandBufferBindImagesDeferred), FN(nvnCommandBufferBindSeparateSamplersDeferred),
    FN(nvnCommandBufferBindSeparateTexturesDeferred),
    FN(nvnCommandBufferBindStorageBuffersDeferred), FN(nvnCommandBufferBindTexturesDeferred),
    FN(nvnCommandBufferBindUniformBuffersDeferred), FN(nvnCommandBufferEvaluateDlss),
    FN(nvnCommandBufferPushComputeConstants), FN(nvnCommandBufferPushComputeConstantsDeferred),
    FN(nvnCommandBufferPushGraphicsConstants), FN(nvnCommandBufferPushGraphicsConstantsDeferred),
    FN(nvnCommandBufferSetGeometryProcessingMode), FN(nvnCommandBufferSetProvokingVertexMode),

    AS(nvnSamplerPoolFinalize, nvnTexturePoolFinalize),
    AS(nvnSamplerPoolGetMemoryPool, nvnTexturePoolGetMemoryPool),
    AS(nvnSamplerPoolGetMemoryOffset, nvnTexturePoolGetMemoryOffset),
    AS(nvnSamplerPoolGetSize, nvnTexturePoolGetSize),
    AS(nvnCommandBufferBindTransformFeedbackBuffers, nvnCommandBufferBindTransformFeedbackBuffer),
    AS(nvnCommandBufferClearColori, nvnCommandBufferClearColor),
    AS(nvnCommandBufferClearColorui, nvnCommandBufferClearColor),
    AS(nvnCommandBufferClearTexturei, nvnCommandBufferClearTexture),
    AS(nvnCommandBufferClearTextureui, nvnCommandBufferClearTexture),
    AS(nvnCommandBufferSetCopyEnableConditional, nvnCommandBufferSetComputeEnableConditional),
    AS(nvnCommandBufferTiledDownsample, nvnCommandBufferDownsample),
    AS(nvnCommandBufferTiledDownsampleTextureView, nvnCommandBufferDownsampleTextureView),
    AS(nvnDeviceGetSeparateTextureHandle, nvnDeviceGetTexelFetchHandle),
    AS(nvnDeviceRegisterFastClearColor, fast_clear_none),
    AS(nvnDeviceRegisterFastClearColori, fast_clear_none),
    AS(nvnDeviceRegisterFastClearColorui, fast_clear_none),
    AS(nvnDeviceRegisterFastClearDepth, fast_clear_none),
    AS(nvnDeviceRegisterFastClearStencil, fast_clear_none),
    AS(nvnQueueGetTotalCommandMemoryUsed, queue_memory_used),
    AS(nvnQueueGetTotalComputeMemoryUsed, queue_memory_used),
    AS(nvnQueueGetTotalControlMemoryUsed, queue_memory_used),

    QUIET(nvnCommandBufferSetTiledCacheAction), QUIET(nvnCommandBufferSetTiledCacheTileSize),
    QUIET(nvnCommandBufferSetShaderScratchMemory), QUIET(nvnCommandBufferPushDebugGroupGraphics),
    QUIET(nvnCommandBufferPopDebugGroupGraphics), QUIET(nvnCommandBufferPushDebugGroupCompute),
    QUIET(nvnCommandBufferPopDebugGroupCompute), QUIET(nvnCommandBufferInsertDebugMarker),
    QUIET(nvnTexturePoolSetDebugLabel), QUIET(nvnSamplerPoolSetDebugLabel),
    QUIET(nvnMemoryPoolSetDebugLabel), QUIET(nvnTextureSetDebugLabel),
    QUIET(nvnBufferSetDebugLabel), QUIET(nvnProgramSetDebugLabel), QUIET(nvnSyncSetDebugLabel),
    QUIET(nvnQueueSetDebugLabel), QUIET(nvnWindowSetDebugLabel),
    QUIET(nvnCommandBufferSetDebugLabel), QUIET(nvnSamplerSetDebugLabel),
    QUIET(nvnDeviceSetIntermediateShaderCache), QUIET(nvnQueueResetMemoryUsageCounts),
    QUIET(nvnCommandBufferInsertCheckpointDynamic), QUIET(nvnCommandBufferInsertCheckpointStatic),
    QUIET(nvnCommandBufferInsertDebugMarkerCompute),
    QUIET(nvnCommandBufferInsertDebugMarkerGraphics), QUIET(nvnCommandBufferPopDebugGroup),
    QUIET(nvnCommandBufferPushDebugGroup), QUIET(nvnCommandBufferRestoreZCullData),
    QUIET(nvnCommandBufferSaveZCullData), QUIET(nvnDeviceSetAutomaticCheckpointsByDebugGroup),
    QUIET(nvnDeviceSetAutomaticCheckpointsEnable), QUIET(nvnDeviceSetAutomaticCheckpointsMask),
    QUIET(nvnDeviceSetAutomaticCheckpointsSamplingInterval),
    QUIET(nvnDeviceSetCheckpointCallStacksEnable), QUIET(nvnDeviceSetCheckpointMaxCallStacksDepth),
    QUIET(nvnDeviceSetDebugLabel), QUIET(nvnProgramBuilderSetDebugDataHashes),
    QUIET(nvnDlssNetworkBuilderSetDevice), QUIET(nvnDlssNetworkBuilderSetMaxEvaluationEntries),
    QUIET(nvnDlssNetworkBuilderSetStorage), QUIET(nvnDlssNetworkBuilderSetTextureIDs),
    QUIET(nvnDlssParametersSetEvaluationIndex),

    NOT_HERE(LISTED) NOT_NEEDED(LISTED)
};
#define ENTRIES (sizeof(g_entries) / sizeof(g_entries[0]))

void *o2n_nvn_lookup(const char *name)
{
    for (unsigned i = 0; i < ENTRIES; i++) {
        if (!o2n_strcmp(g_entries[i].name, name)) {
            return g_entries[i].fn;
        }
    }
    return o2n_nvn_state_lookup(name);
}

unsigned o2n_nvn_implemented(void)
{
    return (unsigned)(ENTRIES + o2n_nvn_state_count);
}

/* --- for movie.c ------------------------------------------------------------------------------------- */

static const uint32_t k_bad_input = MAKERESULT(Module_Libnx, LibnxError_BadInput);

/* Whether p is an initialized texture, and which. */
bool o2n_nvn_movie_texture(const void *p, int *w, int *h, uint32_t *format)
{
    const NvnTex *t = p;
    if (!t || !tex_slot(t)) {
        return false;
    }
    *w = t->width;
    *h = t->height;
    *format = t->format;
    return true;
}

/* Puts a picture of w x h texels of 4 bytes into the texture. */
uint32_t o2n_nvn_movie_write(const void *p, const void *rgba, int w, int h)
{
    const NvnTex *t = p;
    const bool ready = t && t->magic == NVN_TEX_MAGIC && rgba;
    if (!ready || w < 1 || h < 1 || w > t->width || h > t->height) {
        return k_bad_input;
    }
    const NvnCopyRegion picture = {.width = w, .height = h, .depth = 1};
    const size_t line = (size_t)w * 4;
    size_t row, bytes;
    uint8_t *cpu = texel_base(t, &picture, &row, &bytes);
    if (!cpu) { /* tiled: the GPU puts it in */
        NvnCall c = {.op = NC_TEXELS, .a = {0, t->slot, 0}, .p = {NULL, &picture, rgba}};
        return rpc(&c);
    }
    copy_rows(cpu, row, rgba, line, line, h);
    return 0;
}

uint32_t o2n_nvn_movie_signal(void *p)
{
    NvnCall c = {.op = NC_SYNC_SIGNAL, .a = {sync_slot(p)}};
    return c.a[0] ? rpc(&c) : k_bad_input;
}
