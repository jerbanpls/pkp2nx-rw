/*
 * NVN entry points, as the game calls them (on its own threads).
 *
 * Rules for this file: no libnx and no newlib calls (the game's threads have
 * no libnx thread state); memcpy/memset only through o2n_mem*. It is built
 * with floating point (NVN takes floats), so it must not run inside the SVC
 * gate. Work that needs libnx goes to the service thread (nvn_dk.c) through
 * o2n_gfx_run. The only deko3d calls here are its image layout and
 * descriptor code, which call nothing (checked with nm; see the Makefile's
 * game-thread symbol check).
 *
 * Every entry point the game looked up and this file does not implement
 * keeps its stop stub (gfx.c): calling it names the function and stops.
 * Commands the replay cannot do yet are recorded as OP_UNSUPPORTED, counted,
 * and logged once when replayed.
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

NvnState g_nvn;
NvnCensus g_nvn_census[NVN_CENSUS_POOLS];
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

/* What deko3d may use an image of this format for. NVN has no usage flags:
   any texture may be rendered to or copied with the 2D engine (a present
   copies window textures with it), so everything the format can do is asked
   for. deko3d's traits (maxwell/format_traits.inc) rule some out. */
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

/* The deko3d layout of t from level cut on; 0 is the whole chain. deko3d
   sizes each level from the level's own size and the chain's block height
   (dk_image.cpp calcLevelOffset), so a chain that starts at level cut with
   the block height that level has in the full chain lies exactly as those
   levels do there. tex_cut checks that the sizes add up. */
static bool layout_make(const NvnTex *t, uint32_t cut, DkImageLayout *out)
{
    /* Targets that are laid out as 2D slices, with a block height. */
    enum {
        TILED_2D = 1u << NVN_TARGET_2D | 1u << NVN_TARGET_2D_ARRAY |
                   1u << NVN_TARGET_2D_MULTISAMPLE | 1u << NVN_TARGET_2D_MULTISAMPLE_ARRAY |
                   1u << NVN_TARGET_RECTANGLE | 1u << NVN_TARGET_CUBEMAP |
                   1u << NVN_TARGET_CUBEMAP_ARRAY
    };
    const O2nNvnFormat *f = o2n_nvn_format(t->format);
    if (!f || !f->image || t->target > NVN_TARGET_BUFFER ||
        !__atomic_load_n(&g_nvn.device_up, __ATOMIC_ACQUIRE)) {
        return false;
    }
    bool compressed = f->image >= DkImageFormat_RGB_BC1 &&
                      f->image <= DkImageFormat_RGBA_ASTC_12x12_sRGB;
    DkImageLayoutMaker m;
    dkImageLayoutMakerDefaults(&m, g_nvn.dev);
    m.format = (DkImageFormat)f->image;
    m.dimensions[0] = at_least_one(t->width);

    if (t->target == NVN_TARGET_BUFFER) {
        /* Texels in a row at the storage offset: no tiling, levels or
           samples (dk_image.cpp: aligned to one texel, width texels long).
           A row of texels cannot be block-compressed. */
        if (compressed) {
            return false;
        }
        m.type = DkImageType_Buffer;
        m.dimensions[1] = m.dimensions[2] = 1;
        m.mipLevels = 1;
        m.msMode = DkMsMode_1x;
        m.flags = (t->flags & NVN_TEX_IMAGE) ? DkImageFlags_UsageLoadStore : 0;
        dkImageLayoutInitialize(out, &m);
        return true;
    }

    m.type = (DkImageType)(t->target + 1);
    m.dimensions[1] = at_least_one(t->height);
    bool partial;
    m.dimensions[2] = o2n_nvn_dk_depth(t->target, t->depth, &partial);
    if (partial) {
        ONCE("NVN: a cube map array texture of depth %d (not whole cubes of 6 faces); deko3d "
             "gets %u cubes",
             t->depth, m.dimensions[2]);
    }
    m.mipLevels = at_least_one(t->levels);
    m.msMode = t->samples >= 8 ? DkMsMode_8x : t->samples >= 4 ? DkMsMode_4x
             : t->samples >= 2 ? DkMsMode_2x : DkMsMode_1x;

    uint32_t flags = 0;
    if (!compressed) {
        flags = format_usage(f->image, t->target);
        /* Games ask for IMAGE on nearly everything, compressed textures
           (which cannot be stored to) included. deko3d reads the flag in
           its debug checks only. */
        if (t->flags & NVN_TEX_IMAGE) {
            flags |= DkImageFlags_UsageLoadStore;
        }
    }
    if (t->flags & NVN_TEX_DISPLAY) {
        flags |= DkImageFlags_UsagePresent;
    }

    bool tiled_2d = false;
    if (t->flags & (NVN_TEX_LINEAR | NVN_TEX_LINEAR_RENDER_TARGET)) {
        flags |= DkImageFlags_PitchLinear;
        m.pitchStride = t->stride > 0 ? (uint32_t)t->stride : 0;
        if (!m.pitchStride) {
            return false;
        }
    } else {
        tiled_2d = (TILED_2D >> t->target) & 1;
        if (tiled_2d) {
            flags |= DkImageFlags_CustomTileSize;
            m.tileSize = (DkTileSize)nvn_tile_h(t);
        } else if (t->target == NVN_TARGET_3D && t->has_layout) {
            /* For a 3D image deko3d takes the custom size as the block's
               depth and always uses a height of one GOB. */
            uint32_t gobs_z = t->layout[0] >> 4;
            flags |= DkImageFlags_CustomTileSize;
            m.tileSize = gobs_z > DkTileSize_ThirtyTwoGobs ? DkTileSize_SixteenGobs
                                                           : (DkTileSize)gobs_z;
            if (t->layout[0] & 0xF) {
                ONCE("NVN: a packaged 3D texture asks for a block height of %u GOBs; deko3d keeps "
                     "one GOB for 3D images",
                     1u << (t->layout[0] & 0xF));
            }
        }
        if (t->has_layout && (t->layout[1] & 0xF)) {
            ONCE("NVN: a packaged texture has a width alignment (%u GOBs, sparse tiles); "
                 "deko3d does not pad it",
                 1u << (t->layout[1] & 0xF));
        }
    }
    m.flags = flags;

    if (cut) {
        if (!tiled_2d || t->target != NVN_TARGET_2D || cut >= m.mipLevels) {
            return false;
        }
        for (int i = 0; i < 2; i++) {
            uint32_t size = m.dimensions[i] >> cut;
            m.dimensions[i] = size ? size : 1;
        }
        m.mipLevels -= cut;
        /* An image's first level gets its block height as set, only later
           levels shrink it (deko3d adjustTileSize halves it while half of it
           still covers the level's rows). So shrink it here, as the full
           chain would have by this level. */
        uint32_t rows = block_rows(t->format, m.dimensions[1]);
        uint32_t tile = (uint32_t)m.tileSize;
        while (tile && (4u << tile) >= rows) {
            tile--;
        }
        m.tileSize = (DkTileSize)tile;
        dkImageLayoutInitialize(out, &m);
        return true;
    }

    dkImageLayoutInitialize(out, &m);
    if (tiled_2d && (t->flags & NVN_TEX_MINIMAL_LAYOUT) && !t->has_layout &&
        m.tileSize != DkTileSize_OneGob) {
        /* MINIMAL_LAYOUT keeps the taller blocks only where they cost no
           memory over blocks of one GOB. */
        DkImageLayout low;
        m.tileSize = DkTileSize_OneGob;
        dkImageLayoutInitialize(&low, &m);
        if (dkImageLayoutGetSize(&low) != dkImageLayoutGetSize(out)) {
            *out = low;
        }
    }
    return true;
}

bool o2n_nvn_layout(const NvnTex *t, DkImageLayout *out)
{
    return layout_make(t, 0, out);
}

bool o2n_nvn_layout_cut(const NvnTex *t, DkImageLayout *out)
{
    return layout_make(t, t->cut, out);
}

static void view_swizzle(DkImageView *out, const uint8_t swizzle[4])
{
    out->swizzle[0] = (DkImageSwizzle)swizzle[0];
    out->swizzle[1] = (DkImageSwizzle)swizzle[1];
    out->swizzle[2] = (DkImageSwizzle)swizzle[2];
    out->swizzle[3] = (DkImageSwizzle)swizzle[3];
}

/* The deko3d view of texture slot tex: what the texture itself was made
   with, then what the game's view v (may be NULL) sets over it. */
bool o2n_nvn_view(uint32_t tex, const NvnView *v, DkImageView *out)
{
    NvnTexHost *h = nvn_tex_host(tex);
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
    if (!v) {
        return true;
    }

    uint32_t set = v->set;
    if (set & NVN_VIEW_SWIZZLE) {
        view_swizzle(out, v->swizzle);
    }
    if (set & NVN_VIEW_DSMODE) {
        out->dsSource = v->dsmode ? DkDsSource_Stencil : DkDsSource_Depth;
    }
    if (set & NVN_VIEW_FORMAT) {
        const O2nNvnFormat *f = o2n_nvn_format(v->format);
        if (f && f->image) {
            out->format = (DkImageFormat)f->image;
        }
    }
    /* Texels in a row cannot be seen as a tiled image, nor the reverse. */
    if ((set & NVN_VIEW_TARGET) && v->target < NVN_TARGET_BUFFER && !h->buffer) {
        out->type = (DkImageType)(v->target + 1);
    }
    if (set & NVN_VIEW_LAYERS) {
        out->layerOffset = v->min_layer;
        out->layerCount = v->nlayers;
    }
    if (set & NVN_VIEW_LEVELS) {
        uint32_t first = v->base_level, count = v->nlevels;
        if (h->cut) {
            /* The image starts at the texture's level h->cut (texture_size):
               shift the range, and keep at least one level of it. A count
               of 0 (all the rest) stays 0. */
            uint32_t stop = first + count;
            first = first > h->cut ? first - h->cut : 0;
            stop = stop > h->cut ? stop - h->cut : 0;
            if (count) {
                count = stop > first ? stop - first : 1;
            }
        }
        out->mipLevelOffset = (uint8_t)first;
        out->mipLevelCount = (uint8_t)count;
    }
    return true;
}

/* --- figures of the game's waits (NvnFeedStat, gpu_frame_ahead) --------------- */

uint64_t g_nvn_wait_ticks[2], g_nvn_wait_max;
NvnFeedStat g_nvn_feed;
/* Per sync: ticks all threads waited for it, and that sum at the last look
   (o2n_nvn_feed_pick, status thread). */
static uint64_t g_sw_ticks[NVN_MAX_SYNCS], g_sw_seen[NVN_MAX_SYNCS];
/* The sync the figures follow (1-based), and when the last wait for it
   returned; 0 again once a fence on it was counted. */
static uint32_t g_feed_slot;
static uint64_t g_feed_ret;
/* The window texture thread's last window wait: when it ended (0 once the
   thread's next fence wait was counted) and how long it was. Pairs of it
   and that fence wait: the last 8, logged when the game changes its present
   interval (NvnFeedStat.ctl_bins has them all). */
static uint64_t g_win_ret, g_win_dur;
static uint64_t g_ctl_t[8], g_ctl_w[8];
static uint32_t g_ctl_n;
/* gpu_frame_ahead: the game's frame sync, and the fence on it that was
   answered early. The fence's words are written while g_nvn_fa_seq is odd,
   before g_nvn_fa_pending; the settle waits for that fence. */
uint32_t g_nvn_fa_slot, g_nvn_fa_pending;
uint32_t g_nvn_fa_seq, g_nvn_fa_val;
volatile uint32_t *g_nvn_fa_sem;
uint64_t g_nvn_fa_answers, g_nvn_fa_prev_waits, g_nvn_fa_later;

/* The sync waited for longest since the last call (1-based, 0: none was),
   and how long. The figures follow it from here on. */
uint32_t o2n_nvn_feed_pick(uint64_t *ticks)
{
    uint64_t most = 0;
    uint32_t slot = 0;
    for (uint32_t i = 0; i < NVN_MAX_SYNCS; i++) {
        uint64_t now = __atomic_load_n(&g_sw_ticks[i], __ATOMIC_RELAXED);
        uint64_t waited = now - g_sw_seen[i];
        g_sw_seen[i] = now;
        if (waited > most) {
            most = waited;
            slot = i + 1;
        }
    }
    *ticks = most;
    if (!slot) {
        return 0;
    }
    /* It is the frame sync for gpu_frame_ahead if it came out first twice in
       a row and its waiter is the thread that takes the window textures. */
    uint64_t waiter = __atomic_load_n(&g_nvn_feed.wait_tls, __ATOMIC_RELAXED);
    if (!__atomic_load_n(&g_nvn_fa_slot, __ATOMIC_RELAXED) &&
        slot == __atomic_load_n(&g_feed_slot, __ATOMIC_RELAXED) && waiter &&
        waiter == __atomic_load_n(&g_nvn_feed.win_tls, __ATOMIC_RELAXED) &&
        __atomic_load_n(&g_nvn.syncs[slot - 1].used, __ATOMIC_ACQUIRE)) {
        __atomic_store_n(&g_nvn_fa_slot, slot, __ATOMIC_RELAXED);
    }
    __atomic_store_n(&g_feed_slot, slot, __ATOMIC_RELAXED);
    return slot;
}

bool g_nvn_present_game;
uint64_t g_nvn_acquire_waits, g_nvn_acquire_wait_ticks;
uint32_t g_nvn_ts_want, g_nvn_ts_done;
/* gpu_present_wait = game: the thread that last took a window texture (TLS
   address), and the present after which that texture is free. The replay
   holds what this thread queues until that present has run
   (NvnPostEntry.need), so a game that never waits for the texture's sync
   still draws into it only after it was shown. */
static uint64_t g_acq_tls;
static uint32_t g_acq_need;

void o2n_nvn_set_present_wait(bool game)
{
    g_nvn_present_game = game;
}

/* --- calls to the service thread ---------------------------------------------- */

/* Runs c on the service thread, after everything queued before it, and
   waits for the answer. */
static uint32_t rpc(NvnCall *c)
{
    uint32_t op = c->op;
    uint64_t start = armGetSystemTick();
    uint32_t rc = o2n_gfx_run(o2n_nvn_service, c, NVN_RPC_MS);
    uint64_t took = armGetSystemTick() - start;

    bool for_gpu = op == NC_SYNC_POLL || op == NC_QUEUE_FINISH || op == NC_PRESENT;
    __atomic_fetch_add(&g_nvn_wait_ticks[!for_gpu], took, __ATOMIC_RELAXED);
    uint64_t max = __atomic_load_n(&g_nvn_wait_max, __ATOMIC_RELAXED);
    while (max < took && !__atomic_compare_exchange_n(&g_nvn_wait_max, &max, took, true,
                                                      __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
    }
    if (rc) {
        O2N_ERR("NVN: service call %u failed: 0x%x", c->op, rc);
        c->result = rc;
    }
    /* gfx has written its own line about a slow call by now; this one names
       the call. */
    static uint32_t slow_lines;
    uint64_t ns = armTicksToNs(took);
    if (ns >= 100000000ull && __atomic_fetch_add(&slow_lines, 1, __ATOMIC_RELAXED) < 32) {
        u64 tid = 0;
        svcGetThreadId(&tid, CUR_THREAD_HANDLE);
        O2N_INFO("NVN: that slow service call of thread %lu was op %u (NC_*, %lu ms)",
                 (unsigned long)tid, op, (unsigned long)(ns / 1000000ull));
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
    uint32_t was = 0;
    if (!__atomic_compare_exchange_n(l, &was, 1, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
        while (__atomic_exchange_n(l, 2, __ATOMIC_ACQUIRE)) {
            svcWaitForAddress(l, ArbitrationType_WaitIfEqual, 2, -1);
        }
    }
}

static void post_unlock(uint32_t *l)
{
    if (__atomic_exchange_n(l, 0, __ATOMIC_RELEASE) == 2) {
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

/* Where the ring's head would be after a submit of n lists of len[] entries. */
static uint32_t ring_after(uint32_t pos, const uint32_t *len, uint32_t n)
{
    if (n) {
        ring_take(&pos, n); /* the list of handles itself */
    }
    for (uint32_t i = 0; i < n; i++) {
        ring_take(&pos, len[i]);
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
        if ((uint32_t)pieces > __atomic_load_n(&g_nvn_post.long_most, __ATOMIC_RELAXED)) {
            __atomic_store_n(&g_nvn_post.long_most, (uint32_t)pieces, __ATOMIC_RELAXED);
        }
    }
    return 0;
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
    uint32_t len[NVN_POST_HANDLES];
    int32_t bad = post_measure(h, n, len);
    if (!__atomic_load_n(&q->on, __ATOMIC_ACQUIRE)) {
        return false;
    }
    if (bad) {
        bool long_list = bad == -2;
        __atomic_add_fetch(&q->sync_calls, 1, __ATOMIC_RELAXED);
        __atomic_add_fetch(long_list ? &q->sync_long : &q->sync_broken, 1, __ATOMIC_RELAXED);
        NOTE_ONCE("NVN: a submit of %u command buffers is made synchronously: %s", n,
                  bad == 1    ? "more than the queue holds"
                  : long_list ? "a list is too long to copy"
                              : "a list does not read as one");
        return false;
    }
    if (o2n_gfx_stuck()) {
        __atomic_add_fetch(&q->sync_calls, 1, __ATOMIC_RELAXED);
        return false;
    }

    uint32_t end;
    for (post_lock(&q->lock);; post_lock(&q->lock)) {
        end = ring_after(q->ctl_head, len, n);
        uint32_t need = end - q->ctl_head;
        if (need > NVN_POST_CTL) {
            post_unlock(&q->lock);
            __atomic_add_fetch(&q->sync_calls, 1, __ATOMIC_RELAXED);
            __atomic_add_fetch(&q->sync_ring, 1, __ATOMIC_RELAXED);
            NOTE_ONCE("NVN: a submit of %u command buffers is made synchronously: its %u "
                      "control entries do not fit the copy ring (%u)",
                      n, need, NVN_POST_CTL);
            return false;
        }
        if (q->head - __atomic_load_n(&q->tail, __ATOMIC_ACQUIRE) < NVN_POST_SLOTS &&
            end - __atomic_load_n(&q->ctl_tail, __ATOMIC_ACQUIRE) <= NVN_POST_CTL) {
            break; /* room, and the lock is held */
        }
        /* The service thread is a full queue behind: give it time. If it is
           stuck there will never be room; rpc then fails at once. */
        post_unlock(&q->lock);
        if (o2n_gfx_stuck()) {
            return false;
        }
        __atomic_add_fetch(&q->full_waits, 1, __ATOMIC_RELAXED);
        o2n_gfx_kick();
        svcSleepThread(200000);
    }

    NvnPostEntry *e = &q->e[q->head % NVN_POST_SLOTS];
    e->c = *c;
    e->handles = NULL;
    if (n) {
        /* The same steps as ring_after, now with the copies. */
        uint32_t pos = q->ctl_head;
        uint64_t *handles = &q->ctl[ring_take(&pos, n) % NVN_POST_CTL];
        for (uint32_t i = 0; i < n; i++) {
            uint64_t *list = &q->ctl[ring_take(&pos, len[i]) % NVN_POST_CTL];
            o2n_nvn_cmd_flatten(h[i], list, (int32_t)len[i] - 1);
            handles[i] = (uint64_t)(uintptr_t)list;
        }
        e->handles = handles;
    }
    q->ctl_head = end;
    e->ctl_end = end;

    e->need = 0;
    if (g_nvn_present_game && tls_self() == __atomic_load_n(&g_acq_tls, __ATOMIC_ACQUIRE)) {
        uint32_t need = __atomic_load_n(&g_acq_need, __ATOMIC_ACQUIRE);
        if ((int32_t)(__atomic_load_n(&q->presents_run, __ATOMIC_ACQUIRE) - need) < 0) {
            e->need = need;
        }
    }
    if (c->op == NC_QUEUE_FENCE) {
        __atomic_add_fetch(&g_nvn.syncs[(uint32_t)c->a[1] - 1].posted, 1, __ATOMIC_RELEASE);
    } else if (c->op == NC_PRESENT) {
        uint32_t seq = __atomic_add_fetch(&q->presents_posted, 1, __ATOMIC_RELEASE);
        uint32_t ahead = seq - __atomic_load_n(&q->presents_run, __ATOMIC_ACQUIRE);
        if (ahead > __atomic_load_n(&q->presents_most, __ATOMIC_RELAXED)) {
            __atomic_store_n(&q->presents_most, ahead, __ATOMIC_RELAXED);
        }
        /* The last present of this window texture (gpu_present_wait). */
        uint64_t win = c->a[1];
        uint32_t tex = (uint32_t)c->a[2];
        if (win && win <= NVN_MAX_WINDOWS && tex < NVN_WINDOW_TEXTURES) {
            __atomic_store_n(&g_nvn.wins[win - 1].present_seq[tex], seq, __ATOMIC_RELEASE);
        }
    }
    __atomic_store_n(&q->head, q->head + 1, __ATOMIC_RELEASE);
    q->posts[kind]++;
    post_unlock(&q->lock);
    o2n_gfx_kick();
    return true;
}

/* Before a present is queued: waits until fewer than NVN_POST_PRESENTS_AHEAD
   presents are queued and not run. Counts as waiting for the display. */
static void present_room(void)
{
    NvnPost *q = &g_nvn_post;
    if (!__atomic_load_n(&q->on, __ATOMIC_ACQUIRE)) {
        return;
    }
    uint64_t start = 0;
    uint32_t run = __atomic_load_n(&q->presents_run, __ATOMIC_ACQUIRE);
    while (__atomic_load_n(&q->presents_posted, __ATOMIC_ACQUIRE) - run >=
               NVN_POST_PRESENTS_AHEAD &&
           !o2n_gfx_stuck()) {
        if (!start) {
            start = armGetSystemTick();
            __atomic_add_fetch(&q->present_waits, 1, __ATOMIC_RELAXED);
        }
        o2n_gfx_kick();
        svcWaitForAddress(&q->presents_run, ArbitrationType_WaitIfEqual, (s32)run, 100000000ll);
        run = __atomic_load_n(&q->presents_run, __ATOMIC_ACQUIRE);
    }
    if (start) {
        __atomic_fetch_add(&g_nvn_wait_ticks[0], armGetSystemTick() - start, __ATOMIC_RELAXED);
    }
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
    NvnPoolHost *h = pool_host(p);
    if (!h) {
        return 0;
    }
    if (__atomic_load_n(&h->state, __ATOMIC_ACQUIRE) == 0) {
        NvnCall c = {.op = NC_POOL_BLOCK, .a = {p->slot}};
        rpc(&c);
    }
    return pool_whole(h) ? h->gpu : 0;
}

/* The GPU address of [off, off + size) if one partial block of the pool
   covers it, else 0. The window index gives it without a service call. */
static uint64_t partial_addr(const NvnPoolHost *h, uint64_t off, uint64_t size)
{
    NvnRange **win = __atomic_load_n(&h->win, __ATOMIC_ACQUIRE);
    uint64_t w = off >> NVN_RANGE_SHIFT;
    if (!win || w >= h->nwin) {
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

/* The GPU address of [off, off + size) in the pool of a slot, as the game is
   told it; 0 if there is none. standin (buffers): if the range cannot get
   memory, the address of the service's stand-in block, so that the GPU never
   reads at 0. */
static uint64_t slot_range_addr(uint32_t slot, int64_t off, uint64_t size, bool standin)
{
    NvnPoolHost *h = pool_at(slot);
    if (!h || off < 0) {
        return 0;
    }
    size = size ? size : 1;
    /* The game now knows an address in this virtual pool, so from here on
       MapVirtual has to map each run at once (nvn_vpool.c). */
    if ((h->flags & NVN_POOL_VIRTUAL) && !__atomic_load_n(&h->vraw, __ATOMIC_ACQUIRE)) {
        __atomic_store_n(&h->vraw, 1, __ATOMIC_RELEASE);
    }
    /* Runs still to be mapped (vpend): the service thread has to map those
       under the range before the address is used. */
    if (pool_whole(h) && !__atomic_load_n(&h->vpend, __ATOMIC_ACQUIRE)) {
        return h->gpu + (uint64_t)off;
    }
    /* A shader code pool can have partial blocks as well, made for textures
       in it before it had its own address. Those addresses must never reach
       the game here: it names its shaders by the addresses it is told, and a
       real one could not be traced back to the shader's code
       (NVN_SHADER_POOL_GPU). The service thread gives the pool its made-up
       address. */
    uint64_t gpu = (h->flags & NVN_POOL_SHADER_CODE) ? 0 : partial_addr(h, (uint64_t)off, size);
    return gpu ? gpu : range_call(slot, (uint64_t)off, size, standin ? NVN_RANGE_STANDIN : 0u);
}

static uint64_t range_addr(const NvnPool *p, int64_t off, uint64_t size, bool standin)
{
    return pool_host(p) ? slot_range_addr(p->slot, off, size, standin) : 0;
}

/* The same for an address the GPU itself will read or write: in a shader
   code pool that is a partial block, not the made-up address. */
static uint64_t slot_data_addr(uint32_t slot, int64_t off, uint64_t size, bool standin)
{
    const NvnPoolHost *h = pool_at(slot);
    if (!h || off < 0 || !(h->flags & NVN_POOL_SHADER_CODE)) {
        return slot_range_addr(slot, off, size, standin);
    }
    size = size ? size : 1;
    uint64_t gpu = partial_addr(h, (uint64_t)off, size);
    return gpu ? gpu
               : range_call(slot, (uint64_t)off, size,
                            NVN_RANGE_DATA | (standin ? NVN_RANGE_STANDIN : 0u));
}

static uint64_t data_addr(const NvnPool *p, int64_t off, uint64_t size, bool standin)
{
    return pool_host(p) ? slot_data_addr(p->slot, off, size, standin) : 0;
}

/* The game gave a command a buffer address in the space where shader code
   pools have their made-up addresses (nvnBufferGetAddress of a buffer in
   one): the real address of those n bytes, or a itself if no such pool holds
   them. */
static uint64_t shader_pool_data(uint64_t a, uint64_t n, const char *what)
{
    uint64_t slot = (a - (1ull << 40)) >> 32, off = a & 0xFFFFFFFFull;
    const NvnPoolHost *h = pool_at((uint32_t)slot);
    if (!h || !__atomic_load_n(&h->used, __ATOMIC_ACQUIRE) ||
        !(h->flags & NVN_POOL_SHADER_CODE) || !pool_whole(h) ||
        h->gpu != NVN_SHADER_POOL_GPU(slot) || off + (n ? n : 1) > h->size) {
        ONCE("NVN: %s: address 0x%lx lies where shader code pools are named but in none of "
             "them; the address is left as it is",
             what, (unsigned long)a);
        return a;
    }
    uint64_t gpu = slot_data_addr((uint32_t)slot, (int64_t)off, n, true);
    NOTE_ONCE("NVN: %s: address 0x%lx is data in shader code pool %u (+ 0x%lx); used as its "
              "GPU address 0x%lx (0x%lx bytes)",
              what, (unsigned long)a, (unsigned)slot, (unsigned long)off, (unsigned long)gpu,
              (unsigned long)n);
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
uint64_t g_nvn_addr_slow, g_nvn_addr_walks, g_nvn_addr_ticks;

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
    uint32_t top = __atomic_load_n(&g_pool_top, __ATOMIC_RELAXED);
    while (top < slot && !__atomic_compare_exchange_n(&g_pool_top, &top, slot, true,
                                                      __ATOMIC_RELEASE, __ATOMIC_RELAXED)) {
    }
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
   blocks: a walk over all its windows, thousands for a large pool. */
static bool pool_gpu_holds(const NvnPoolHost *h, uint64_t a)
{
    if (pool_whole(h) && h->gpu && a >= h->gpu && a - h->gpu < h->size) {
        return true;
    }
    NvnRange **win = __atomic_load_n(&h->win, __ATOMIC_ACQUIRE);
    for (uint32_t w = 0; win && w < h->nwin; w++) {
        const NvnRange *r = __atomic_load_n(&win[w], __ATOMIC_ACQUIRE);
        if (r && a >= r->gpu && a - r->gpu < r->hi - r->lo) {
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
    __atomic_add_fetch(&g_nvn_addr_walks, 1, __ATOMIC_RELAXED);
    uint32_t top = __atomic_load_n(&g_pool_top, __ATOMIC_ACQUIRE);
    for (uint32_t i = 0; i < top; i++) {
        const NvnPoolHost *h = &g_nvn.pools[i];
        if (__atomic_load_n(&h->used, __ATOMIC_ACQUIRE) && pool_gpu_holds(h, a)) {
            return true;
        }
    }
    return false;
}

/* The third step: the pool (1-based slot) whose memory holds [a, a + n), with
   the offset in *off; 0 if none. *cross: some pool holds the first of those
   bytes but not the last. */
static uint32_t cpu_pool(uint64_t a, uint64_t n, uint64_t *off, bool *cross)
{
    *cross = false;
    if (!cpu_grain_hit(a)) {
        return 0;
    }
    uint32_t top = __atomic_load_n(&g_pool_top, __ATOMIC_ACQUIRE);
    for (uint32_t slot = 1; slot <= top; slot++) {
        const NvnPoolHost *h = &g_nvn.pools[slot - 1];
        if (__atomic_load_n(&h->used, __ATOMIC_ACQUIRE) && !(h->flags & NVN_POOL_VIRTUAL)) {
            uint32_t r = o2n_cpuaddr_in_pool(a, n, (uint64_t)(uintptr_t)h->cpu, h->size, off);
            if (r == O2N_CPUADDR_IN) {
                return slot;
            }
            *cross |= r == O2N_CPUADDR_CROSS;
        }
    }
    return 0;
}

/* Steps two and three. *noted: this command's one info line was written. */
static uint64_t buf_addr_lookup(uint64_t a, uint64_t n, const char *what, bool *noted,
                                bool shrink)
{
    uint64_t off = 0;
    bool cross;
    /* A number that is both a GPU address and a pointer is taken as the GPU
       address. The first few of these check for that, to have it logged. */
    if (gpu_given(a)) {
        static uint32_t looks;
        if (__atomic_add_fetch(&looks, 1, __ATOMIC_RELAXED) <= 16 && cpu_pool(a, n, &off, &cross)) {
            NOTE_ONCE("NVN: %s: address 0x%lx is both a pool's memory and a GPU address the "
                      "runtime gave the game; used as the GPU address",
                      what, (unsigned long)a);
        }
        return a;
    }
    uint32_t slot = cpu_pool(a, n, &off, &cross);
    if (!slot) {
        if (!cross) {
            return a;
        }
        if (shrink) {
            ONCE("NVN: %s: 0x%lx bytes at 0x%lx begin in a pool's memory and end past it; the "
                 "address is moved over its first byte",
                 what, (unsigned long)n, (unsigned long)a);
            n = 1;
            slot = cpu_pool(a, n, &off, &cross);
        }
        if (!slot) {
            ONCE("NVN: %s: 0x%lx bytes at 0x%lx begin in a pool's memory and end past it; the "
                 "address is left as it is",
                 what, (unsigned long)n, (unsigned long)a);
            return a;
        }
    }
    uint64_t gpu = slot_data_addr(slot, (int64_t)off, n, true);
    if (__atomic_exchange_n(noted, true, __ATOMIC_RELAXED)) {
        return gpu ? gpu : a;
    }
    if (g_nvn.pools[slot - 1].flags & NVN_POOL_CPU_NO_ACCESS) {
        /* Its pages may have been given back: not read. */
        O2N_INFO("NVN: %s: address 0x%lx is pool %u's memory + 0x%lx (a Switch 2 maps the "
                 "pool there on the GPU too); used as its GPU address 0x%lx (0x%lx bytes)",
                 what, (unsigned long)a, slot, (unsigned long)off, (unsigned long)gpu,
                 (unsigned long)n);
    } else {
        /* With what the CPU reads halfway in. A movie player fills its source
           just before the copy, so a GPU result that does not match this
           word means the GPU read other memory. */
        uint64_t mid = (a + n / 2) & ~3ull;
        O2N_INFO("NVN: %s: address 0x%lx is pool %u's memory + 0x%lx (a Switch 2 maps the "
                 "pool there on the GPU too); used as its GPU address 0x%lx (0x%lx bytes; "
                 "the word at +0x%lx reads %08x now)",
                 what, (unsigned long)a, slot, (unsigned long)off, (unsigned long)gpu,
                 (unsigned long)n, (unsigned long)(mid - a),
                 *(const volatile uint32_t *)(uintptr_t)mid);
    }
    return gpu ? gpu : a;
}

/* The GPU address for the n bytes at a, an address the game gave the command
   what. shrink: bytes that run past the end of the pool they begin in are
   still moved, by their first byte, instead of left alone. */
static uint64_t buf_addr(uint64_t a, uint64_t n, const char *what, bool *noted, bool shrink)
{
    if (a - NVN_SHADER_POOL_LO < NVN_SHADER_POOL_HI - NVN_SHADER_POOL_LO) {
        return shader_pool_data(a, n, what); /* past the GPU's 40 bits: a made-up address */
    }
    if (!cpu_grain_hit(a)) {
        return a;
    }
    uint64_t start = armGetSystemTick();
    uint64_t gpu = buf_addr_lookup(a, n, what, noted, shrink);
    __atomic_add_fetch(&g_nvn_addr_slow, 1, __ATOMIC_RELAXED);
    __atomic_add_fetch(&g_nvn_addr_ticks, armGetSystemTick() - start, __ATOMIC_RELAXED);
    return gpu;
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

/* The CPU's pointer to [gpu, gpu + size), if one pool with a whole GPU block
   and CPU memory holds it all; else NULL. */
const uint8_t *o2n_nvn_gpu_to_cpu(uint64_t gpu, uint64_t size)
{
    int in = o2n_nvn_gpu_pool(gpu);
    if (!in) {
        return NULL;
    }
    uint32_t slot = in > 0 ? (uint32_t)in : 1, last = in > 0 ? slot : nvn_pools_top();
    for (; slot <= last; slot++) {
        const NvnPoolHost *h = &g_nvn.pools[slot - 1];
        if (h->used && h->cpu && pool_whole(h) && gpu >= h->gpu &&
            gpu - h->gpu + size <= h->size) {
            return h->cpu + (gpu - h->gpu);
        }
    }
    return NULL;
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

void o2n_nvn_set_cached_pools(uint32_t mode)
{
    g_cached_pools = mode;
}

bool o2n_nvn_pool_cpu_cached(uint32_t flags)
{
    return g_cached_pools == O2N_CACHED_POOLS_CACHED && (flags & NVN_POOL_CPU_CACHED);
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
        ONCE("NVN: %u packaged texture(s) in a CPU-visible pool changed after "
             "nvnTextureInitialize without a flush: the new data is drawn in the Switch 2's "
             "tiling, not converted",
             missed);
    }
    O2N_INFO("NVN: watched textures (%s): %u made, %u tracked; empty at init %u; registered "
             "%u, changed by then %u; changed at any check %u; flushed by the game %u; GPU "
             "buffer copy into the storage %u; texture copy or WriteTexels %u",
             why, __atomic_load_n(&g_watch_total, __ATOMIC_RELAXED), tracked, have[0], have[1],
             have[2], have[3], have[4], have[5], have[6]);
}

/* nvnTextureInitialize of an asset texture. The first skip bytes of its
   storage are levels left out (tex_cut): given back, so not to be read. */
static void watch_add(const NvnTex *t, uint64_t skip)
{
    uint32_t total = __atomic_add_fetch(&g_watch_total, 1, __ATOMIC_RELAXED);
    if (total == 64 || total == 512 || total % 4096 == 0) {
        watch_summary("so far");
    }
    const NvnPool *p = t->pool;
    if (!p || p->magic != NVN_POOL_MAGIC) {
        return;
    }
    uint32_t i = __atomic_fetch_add(&g_watch_n, 1, __ATOMIC_RELAXED);
    if (i >= WATCH_MAX) {
        return;
    }
    if (skip >= t->storage_size) {
        skip = 0;
    }
    const NvnPoolHost *h = pool_at(p->slot);
    bool visible = p->mem && !(p->flags & NVN_POOL_CPU_NO_ACCESS);
    WatchTex *w = &g_watch[i];
    w->tex = t->slot;
    w->pool = p->slot;
    w->serial = h ? __atomic_load_n(&h->serial, __ATOMIC_RELAXED) : 0;
    w->off = (uint64_t)t->off + skip;
    w->size = t->storage_size - skip;
    w->gpu = t->gpu;
    w->cpu = visible ? p->mem + w->off : NULL;
    w->sig = head_sig(w->cpu, w->size);
    bool empty = visible && !w->sig;
    w->state = empty ? WATCH_EMPTY : 0;
    __atomic_store_n(&g_watch_in_pool[pool_ix(p->slot)], 1, __ATOMIC_RELAXED);
    __atomic_store_n(&w->ready, 1, __ATOMIC_RELEASE);
    if (i < WATCH_LINES) {
        O2N_INFO("NVN: watched texture %u (format 0x%x, %dx%d, %d levels, %s): pool %u flags "
                 "0x%x, offset 0x%lx, 0x%lx bytes, layout bytes %02x %02x; storage %s at init",
                 t->slot, t->format, t->width, t->height, t->levels,
                 t->has_layout ? "packaged" : "compressed", p->slot, p->flags,
                 (unsigned long)t->off, (unsigned long)t->storage_size, t->layout[0],
                 t->layout[1], !visible ? "not CPU-visible" : empty ? "empty" : "filled");
    }
}

/* Has the start of entry i's storage changed since init? when and tick (the
   status check's number) go into the line. The status thread passes its
   copy function: a plain read of lazy memory could fault there, and a map
   that fails waits for that same thread. */
static void watch_check(WatchTex *w, uint32_t i, const char *when, uint32_t tick,
                        int (*copy)(void *, const void *, size_t))
{
    const uint8_t *head = w->cpu;
    if (!head || (watch_state(w) & WATCH_CHANGED)) {
        return;
    }
    if (copy) {
        static uint8_t buf[SIG_BYTES] __attribute__((aligned(16))); /* one thread */
        if (copy(buf, head, watch_read_size(w)) != 0) {
            return; /* not readable now; the next status tries again */
        }
        head = buf;
    }
    if (head_sig(head, w->size) != w->sig && watch_set(w, WATCH_CHANGED) && i < WATCH_LINES) {
        O2N_INFO("NVN: watched texture %u changed since init (%s, status tick %u): %08x %08x %08x "
                 "%08x | +32: %08x %08x | +64: %08x %08x",
                 w->tex, when, tick, o2n_rd32(head), o2n_rd32(head + 4), o2n_rd32(head + 8),
                 o2n_rd32(head + 12), o2n_rd32(head + 32), o2n_rd32(head + 36),
                 o2n_rd32(head + 64), o2n_rd32(head + 68));
    }
}

/* Texture slot tex goes into a texture pool. */
static void watch_registered(uint32_t tex)
{
    uint32_t n = watch_count();
    for (uint32_t i = 0; i < n; i++) {
        WatchTex *w = watch_at(i);
        if (!w || w->tex != tex || !watch_set(w, WATCH_REGISTERED)) {
            continue;
        }
        bool earlier = watch_state(w) & WATCH_CHANGED;
        watch_check(w, i, "at its first registration",
                    __atomic_load_n(&g_watch_ticks, __ATOMIC_RELAXED), NULL);
        if (!earlier && (watch_state(w) & WATCH_CHANGED)) {
            watch_set(w, WATCH_REG_FILLED);
        } else if (i < WATCH_LINES) {
            O2N_INFO("NVN: watched texture %u registered; storage %s", tex,
                     !w->cpu ? "not CPU-visible" : earlier ? "changed before" : "as at init");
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
    uint64_t lo = (uint64_t)off, hi = lo + n;
    uint32_t count = watch_count();
    for (uint32_t i = 0; i < count; i++) {
        WatchTex *w = watch_at(i);
        if (w && w->pool == p->slot && lo < w->off + w->size && hi > w->off &&
            watch_set(w, WATCH_FLUSHED) && i < WATCH_LINES) {
            O2N_INFO("NVN: watched texture %u: the game flushed its storage (CPU write)", w->tex);
        }
    }
}

/* A buffer copy or clear of n bytes at GPU address dst. */
static void watch_copied(uint64_t dst, size_t n)
{
    uint32_t count = watch_count();
    for (uint32_t i = 0; i < count; i++) {
        WatchTex *w = watch_at(i);
        if (w && w->gpu && dst < w->gpu + w->size && dst + n > w->gpu &&
            watch_set(w, WATCH_COPIED) && i < WATCH_LINES) {
            O2N_INFO("NVN: watched texture %u: a GPU buffer copy writes into its storage "
                     "(0x%lx bytes)",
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
#define MARK_PAIRS 2u
#define MARK_NONE 0xFFFFFFFFu
typedef struct {
    uint64_t sig; /* spread_sig */
    struct {
        uint32_t at;   /* word index of a word in a chunk at +32; MARK_NONE: no pair */
        uint32_t a, b; /* that word, and the one 32 bytes on */
    } pair[MARK_PAIRS];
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

/* Finds the first pair of words, from byte `from` (a multiple of 128) on,
   that differ between a unit's two chunks. Skips pages that are not mapped. */
static bool mark_pair(TiledMark *m, uint32_t which, const uint8_t *p, uint64_t n, uint64_t from)
{
    bool mapped = false;
    for (uint64_t unit = from; unit + 128 <= n; unit += 128) {
        if (unit == from || ((uintptr_t)(p + unit) & 0xFFF) == 0) {
            mapped = page_mapped(p + unit);
        }
        if (!mapped) {
            continue;
        }
        const volatile uint32_t *w = (const volatile uint32_t *)(p + unit);
        for (uint32_t k = 8; k < 16; k++) {
            uint32_t a = w[k], b = w[k + 8];
            uint64_t at = unit / 4 + k;
            if (a != b && at < MARK_NONE) {
                m->pair[which].at = (uint32_t)at;
                m->pair[which].a = a;
                m->pair[which].b = b;
                return true;
            }
        }
    }
    return false;
}

/* Marks n bytes of converted storage: one pair from the start on, and one
   from the middle on unless the first is there already. */
static void mark_take(TiledMark *m, const uint8_t *p, uint64_t n)
{
    *m = (TiledMark){.sig = spread_sig(p, n), .pair = {{.at = MARK_NONE}, {.at = MARK_NONE}}};
    uint64_t middle = (n / 2) & ~127ull;
    if (mark_pair(m, 0, p, n, 0) && (uint64_t)m->pair[0].at * 4 < middle) {
        mark_pair(m, 1, p, n, middle);
    }
}

/* Whether n bytes of storage still are what the mark was taken from. A mark
   without a pair says no: converting that data again changes nothing, and
   newer data between the samples is not missed. */
static bool mark_holds(const TiledMark *m, const uint8_t *p, uint64_t n)
{
    if (m->pair[0].at == MARK_NONE || spread_sig(p, n) != m->sig) {
        return false;
    }
    for (uint32_t i = 0; i < MARK_PAIRS && m->pair[i].at != MARK_NONE; i++) {
        uint64_t at = (uint64_t)m->pair[i].at * 4;
        const volatile uint32_t *w = (const volatile uint32_t *)(p + at);
        if (at + 36 > n || !page_mapped(p + at) || w[0] != m->pair[i].a ||
            w[8] != m->pair[i].b) {
            return false;
        }
    }
    return true;
}

static TiledDone *done_way(uint64_t cpu, uint32_t way)
{
    uint32_t hash = (uint32_t)(((cpu >> 7) * 0x9E3779B97F4A7C15ull) >> 40);
    return &g_done[(hash + way) % DONE_MAX];
}

/* Notes storage converted whole. Its place in the table: the one it has, or
   a free one, or that of the oldest note there. Lock held. */
static void done_note(uint64_t cpu, uint64_t size, uint64_t skip, const TiledMark *m, bool flush)
{
    if (!cpu || size > UINT32_MAX || skip >= size) {
        return;
    }
    TiledDone *place = NULL;
    for (uint32_t way = 0; way < DONE_WAYS; way++) {
        TiledDone *d = done_way(cpu, way);
        if (d->cpu == cpu && d->size == size && d->skip == skip) {
            place = d;
            break;
        }
        if (!place || (place->cpu &&
                       (!d->cpu || g_done_stamp - d->stamp > g_done_stamp - place->stamp))) {
            place = d;
        }
    }
    *place = (TiledDone){.cpu = cpu,
                         .size = (uint32_t)size,
                         .skip = (uint32_t)skip,
                         .stamp = g_done_stamp++,
                         .flush = flush,
                         .mark = *m};
}

/* How far from its start the storage at cpu holds data converted before
   (at most room bytes, what is left of the pool), 0: none. *flush: by
   flushes. The note may be of another size: of a texture with fewer or more
   levels over the same data. Lock held. */
static uint64_t done_reach(const uint8_t *cpu, uint64_t room, bool *flush)
{
    uint64_t reach = 0;
    for (uint32_t way = 0; way < DONE_WAYS; way++) {
        const TiledDone *d = done_way((uint64_t)(uintptr_t)cpu, way);
        if (d->cpu == (uint64_t)(uintptr_t)cpu && d->size > reach && d->size <= room &&
            d->skip < d->size && spread_mapped(cpu + d->skip, d->size - d->skip) &&
            mark_holds(&d->mark, cpu + d->skip, d->size - d->skip)) {
            reach = d->size;
            *flush = d->flush;
        }
    }
    return reach;
}

/* Candidate i is none any more. Lock held. */
static void tiled_remove(uint32_t i)
{
    NvnTexHost *h = nvn_tex_host(g_tiled[i].tex);
    if (h) {
        __atomic_store_n(&h->raw, 0, __ATOMIC_RELAXED);
    }
    __atomic_fetch_sub(&g_tiled_in_pool[pool_ix(g_tiled[i].pool)], 1, __ATOMIC_RELAXED);
    g_tiled[i] = g_tiled[--g_tiled_n];
}

/* The candidate of a texture slot; g_tiled_n if it has none. Lock held. */
static uint32_t tiled_find(uint32_t tex)
{
    uint32_t i = 0;
    while (i < g_tiled_n && g_tiled[i].tex != tex) {
        i++;
    }
    return i;
}

/* Whether the CPU can write this texture's data in Switch 2 order. */
static bool tiled_layout(const NvnTex *t)
{
    return t->target != NVN_TARGET_BUFFER && t->off >= 0 && !(t->off & 127) &&
           !(t->flags & (NVN_TEX_LINEAR | NVN_TEX_LINEAR_RENDER_TARGET | NVN_TEX_COMPRESSIBLE |
                         NVN_TEX_DISPLAY));
}

/* A texture was made, with skip bytes of levels left out: whether it is a
   candidate now. init: if so, tiled_init runs for it next (asset_tex). */
static bool tiled_add(const NvnTex *t, bool init, uint64_t skip)
{
    const NvnPool *p = t->pool;
    NvnTexHost *h = nvn_tex_host(t->slot);
    uint64_t size = t->storage_size;
    if (!h || !tiled_layout(t) || !p || p->magic != NVN_POOL_MAGIC || !p->mem ||
        (p->flags & NVN_POOL_CPU_NO_ACCESS) || size < 128 || (size & 127) || (skip & 127) ||
        skip >= size) {
        return false;
    }
    uint64_t base = (uint64_t)t->off;
    o2n_spin_lock(&g_tiled_lock);
    uint32_t i = 0;
    while (i < g_tiled_n && (g_tiled[i].pool != p->slot || g_tiled[i].base != base)) {
        i++;
    }
    if (i < g_tiled_n) {
        /* Another texture over the same storage: that one converts it. But
           if that one was done at its init, and the game wrote something
           else there since or this one is longer, this one takes its place,
           and its init converts what is new. Without that init a later flush
           would swap the other's part back, so then it does not. */
        const TiledTex *o = &g_tiled[i];
        bool replace = init && o->at_init &&
                       (base + size > o->end ||
                        !mark_holds(&o->mark, p->mem + o->off, o->end - o->off));
        if (!replace) {
            g_tiled_stat.alias++;
            o2n_spin_unlock(&g_tiled_lock);
            return false;
        }
        g_tiled_stat.took_over++;
        tiled_remove(i);
    }
    if (g_tiled_n == TILED_MAX) {
        g_tiled_stat.full++;
        tiled_remove(0);
    }
    g_tiled[g_tiled_n++] = (TiledTex){.tex = t->slot,
                                      .pool = p->slot,
                                      .base = base,
                                      .off = base + skip,
                                      .end = base + size,
                                      .gpu = t->gpu};
    __atomic_fetch_add(&g_tiled_in_pool[pool_ix(p->slot)], 1, __ATOMIC_RELAXED);
    g_tiled_stat.made++;
    __atomic_store_n(&h->raw, 1, __ATOMIC_RELAXED);
    o2n_spin_unlock(&g_tiled_lock);
    return true;
}

/* Converts what the storage of a new candidate (tiled_add) holds at
   nvnTextureInitialize, but for the part an earlier texture converted: that
   counts to its end, levels it left out included, as they are given back.
   A candidate done at its init that overlaps this one from another start is
   only reported. */
static void tiled_init(const NvnTex *t, uint64_t skip)
{
    const NvnPool *p = t->pool;
    uint8_t *mem = p->mem + t->off;
    uint64_t size = t->storage_size;
    if (skip >= size || !head_sig(mem + skip, size - skip)) {
        return; /* empty: the data comes later, with a flush */
    }
    o2n_spin_lock(&g_tiled_lock);
    uint32_t i = tiled_find(t->slot);
    if (i == g_tiled_n) {
        o2n_spin_unlock(&g_tiled_lock);
        return;
    }
    TiledTex *e = &g_tiled[i];

    bool by_flush = false, changed = false;
    uint64_t before = done_reach(mem, p->size - (uint64_t)t->off, &by_flush);
    uint64_t from = before > skip ? before : skip;
    bool found = from >= size;
    if (found) {
        g_tiled_stat.found++;
    } else {
        changed = swap_chunks(mem + from, size - from);
        dcache_flush(mem + from, size - from);
        g_tiled_stat.init++;
        g_tiled_stat.init_bytes += size - from;
        g_tiled_stat.init_grown += before != 0;
    }
    mark_take(&e->mark, mem + skip, size - skip);
    if (!found) {
        done_note((uint64_t)(uintptr_t)mem, size, skip, &e->mark, false);
    }
    e->lo = e->off;
    e->hi = e->end;
    e->at_init = true;
    e->found = found;

    TiledTex over = {0};
    for (uint32_t k = 0; k < g_tiled_n && !over.tex; k++) {
        const TiledTex *o = &g_tiled[k];
        if (o != e && o->pool == e->pool && o->at_init && o->off != e->off && o->off < e->end &&
            o->end > e->off) {
            over = *o;
        }
    }
    bool log_overlap = over.tex && ++g_tiled_stat.overlaps <= TILED_LINES;
    /* The first conversions (the self-test's are among them) and then some
       of 512 KiB or more. */
    bool log = found ? g_tiled_stat.found <= TILED_LINES_RARE
                     : g_tiled_stat.init <= TILED_LINES ||
                           (size >= 0x80000 && ++g_tiled_stat.init_big <= TILED_LINES_RARE);
    o2n_spin_unlock(&g_tiled_lock);

    if (log) {
        O2N_INFO("NVN: texture %u (format 0x%x, %dx%d, %d levels): Switch 2 tiled data in its "
                 "storage at init (pool %u + 0x%lx, 0x%lx bytes): %s",
                 t->slot, t->format, t->width, t->height, t->levels, p->slot,
                 (unsigned long)t->off, (unsigned long)size,
                 found && by_flush ? "converted before by a flush, left as it is"
                 : found           ? "converted before at an init, left as it is"
                 : before          ? "converted past the part converted before"
                 : changed         ? "converted there"
                                   : "converted there (the exchange changed nothing)");
    }
    if (log_overlap) {
        O2N_INFO("NVN: texture %u (pool %u + 0x%lx..0x%lx) overlaps texture %u (+ 0x%lx..0x%lx), "
                 "both converted at their init: the shared part was converted again if "
                 "it still held the other's data",
                 t->slot, p->slot, (unsigned long)t->off, (unsigned long)(t->off + (int64_t)size),
                 over.tex, (unsigned long)over.off, (unsigned long)over.end);
    }
}

/* The texture is finalized, or the GPU writes it (gpu_write). */
static void tiled_drop(const NvnTex *t, bool gpu_write)
{
    if (!t || t->magic != NVN_TEX_MAGIC) {
        return;
    }
    const NvnTexHost *h = nvn_tex_host(t->slot);
    if (!h || !__atomic_load_n(&h->raw, __ATOMIC_RELAXED)) {
        return;
    }
    o2n_spin_lock(&g_tiled_lock);
    uint32_t i = tiled_find(t->slot);
    if (i < g_tiled_n) {
        g_tiled_stat.gpu_wrote += gpu_write;
        tiled_remove(i);
    }
    o2n_spin_unlock(&g_tiled_lock);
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

/* A flush over a candidate converted at init. True if it still holds what
   init left there: nothing to do. Else the game wrote it again, and it is
   converted like any other. Lock held. */
static bool tiled_flush_same(TiledTex *e, const uint8_t *mem)
{
    TiledShape s = tiled_shape(e);
    if (mark_holds(&e->mark, mem + e->off, e->end - e->off)) {
        if (++g_tiled_stat.flushed_same <= TILED_LINES_RARE) {
            O2N_INFO("NVN: texture %u (format 0x%x, %ux%u; pool %u + 0x%lx, 0x%lx "
                     "bytes): flushed holding what it held after init%s: nothing "
                     "converted",
                     e->tex, s.format, s.width, s.height, e->pool, (unsigned long)e->base,
                     (unsigned long)(e->end - e->base), e->found ? " (found converted there)" : "");
        }
        return true;
    }
    g_tiled_stat.rewritten++;
    if (e->found && ++g_tiled_stat.found_rewritten <= TILED_LINES_RARE) {
        O2N_INFO("NVN: texture %u (format 0x%x, %ux%u; pool %u + 0x%lx): found converted "
                 "at init, written again by its flush: converted there",
                 e->tex, s.format, s.width, s.height, e->pool, (unsigned long)e->base);
    }
    e->at_init = e->found = false;
    e->lo = e->hi = 0;
    return false;
}

/* Converts [a, b) of the pool, a part of e's storage in whole units, but for
   what is done already; whether that changed anything. Lock held. */
static bool tiled_convert(TiledTex *e, uint8_t *mem, uint64_t a, uint64_t b)
{
    if (e->lo == e->hi) {
        if (!swap_chunks(mem + a, b - a)) {
            return false;
        }
        e->lo = a;
        e->hi = b;
        return true;
    }
    bool changed = false;
    if (a < e->lo) {
        changed = swap_chunks(mem + a, (b < e->lo ? b : e->lo) - a);
    }
    if (b > e->hi) {
        uint64_t from = a > e->hi ? a : e->hi;
        changed |= swap_chunks(mem + from, b - from);
    }
    if (!changed) {
        return false;
    }
    if (a <= e->hi && b >= e->lo) {
        e->lo = a < e->lo ? a : e->lo;
        e->hi = b > e->hi ? b : e->hi;
    } else {
        /* There is a gap, and only one range is kept: the larger. A later
           flush over the other part would swap it back; counted. */
        g_tiled_stat.split++;
        if (b - a > e->hi - e->lo) {
            e->lo = a;
            e->hi = b;
        }
    }
    return true;
}

/* nvnMemoryPoolFlushMappedRange of [off, off + n) in p, before the flush
   itself: converts the part of each candidate's storage in it. */
static void tiled_flush(const NvnPool *p, int64_t off, size_t n)
{
    if (!__atomic_load_n(&g_tiled_n, __ATOMIC_RELAXED) || !p || p->magic != NVN_POOL_MAGIC ||
        !p->mem || off < 0 || !n ||
        !__atomic_load_n(&g_tiled_in_pool[pool_ix(p->slot)], __ATOMIC_RELAXED)) {
        return;
    }
    uint64_t lo = (uint64_t)off, hi = lo + n;
    uint32_t i = 0;
    o2n_spin_lock(&g_tiled_lock);
    while (i < g_tiled_n) {
        TiledTex *e = &g_tiled[i];
        if (e->pool != p->slot || lo >= e->end || hi <= e->off) {
            i++;
            continue;
        }
        if (e->at_init && tiled_flush_same(e, p->mem)) {
            tiled_remove(i);
            continue;
        }
        /* In whole units, counted from the storage's start. */
        uint64_t a = lo > e->off ? lo - e->off : 0;
        uint64_t b = (hi < e->end ? hi : e->end) - e->off;
        a = e->off + (a & ~127ull);
        b = e->off + ((b + 127) & ~127ull);
        bool changed = tiled_convert(e, p->mem, a, b);
        if (changed) {
            g_tiled_stat.bytes += b - a;
        }
        if (e->lo != e->off || e->hi != e->end) {
            if (changed && g_tiled_stat.partial++ < TILED_LINES) {
                O2N_INFO("NVN: texture %u: a flush covers part of its storage (0x%lx..0x%lx of "
                         "0x%lx..0x%lx); that part converted",
                         e->tex, (unsigned long)a, (unsigned long)b, (unsigned long)e->off,
                         (unsigned long)e->end);
            }
            i++;
            continue;
        }
        /* All of it is done. */
        if (g_tiled_stat.whole++ < TILED_LINES) {
            TiledShape s = tiled_shape(e);
            O2N_INFO("NVN: texture %u (format 0x%x, %ux%u): Switch 2 tiled data converted at "
                     "the game's flush (pool %u offset 0x%lx, 0x%lx bytes; flush 0x%lx + "
                     "0x%lx)",
                     e->tex, s.format, s.width, s.height, e->pool, (unsigned long)e->off,
                     (unsigned long)(e->end - e->off), (unsigned long)lo, (unsigned long)n);
        }
        TiledMark mark;
        mark_take(&mark, p->mem + e->off, e->end - e->off);
        done_note((uint64_t)(uintptr_t)(p->mem + e->base), e->end - e->base, e->off - e->base,
                  &mark, true);
        g_tiled_stat.flush_noted++;
        tiled_remove(i);
    }
    o2n_spin_unlock(&g_tiled_lock);
}

/* A GPU buffer copy or clear of n bytes at dst. Tiled data that comes that
   way is not converted; the log says so. */
static void tiled_copied(uint64_t dst, size_t n)
{
    if (!__atomic_load_n(&g_tiled_n, __ATOMIC_RELAXED)) {
        return;
    }
    o2n_spin_lock(&g_tiled_lock);
    for (uint32_t i = 0; i < g_tiled_n; i++) {
        const TiledTex *e = &g_tiled[i];
        if (e->gpu && dst < e->gpu + (e->end - e->off) && dst + n > e->gpu) {
            if (g_tiled_stat.copies++ < TILED_LINES) {
                O2N_INFO("NVN: texture %u: a GPU buffer copy (0x%lx bytes) writes into its "
                         "storage; Switch 2 tiled data on that path is not converted",
                         e->tex, (unsigned long)n);
            }
            break;
        }
    }
    o2n_spin_unlock(&g_tiled_lock);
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
    O2N_INFO("NVN: Switch 2 tiled CPU data: %lu candidate textures, %lu converted whole at a "
             "flush (%lu MiB exchanged), %u waiting, %lu written by the GPU, %lu dropped "
             "(list full), %lu with split parts, %lu aliases, %lu GPU copies in",
             (unsigned long)s.made, (unsigned long)s.whole, (unsigned long)(s.bytes >> 20),
             waiting, (unsigned long)s.gpu_wrote, (unsigned long)s.full, (unsigned long)s.split,
             (unsigned long)s.alias, (unsigned long)s.copies);
    /* In two lines: one holds O2N_LOG_LINE_MAX bytes. */
    O2N_INFO("NVN: tiled CPU data at init: %lu converted (%lu MiB, %lu past an earlier "
             "part), %lu found converted, %lu took over, %lu overlaps; then %lu flushed "
             "unchanged, %lu written again; %lu flush conversions noted",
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
    uint32_t used = 0;
    for (uint32_t moved = 0; moved < g_pend_n; moved++) {
        PendTex *next = NULL; /* the lowest not moved yet */
        for (uint32_t i = 0; i < g_pend_n; i++) {
            if (g_pend[i].word0 >= used && (!next || g_pend[i].word0 < next->word0)) {
                next = &g_pend[i];
            }
        }
        if (!next) {
            break;
        }
        for (uint32_t w = 0; w < next->words; w++) {
            g_pend_bits[used + w] = g_pend_bits[next->word0 + w];
            __asm__ volatile("" ::: "memory"); /* or it becomes a memmove call */
        }
        next->word0 = used;
        used += next->words;
    }
    g_pend_used = used;
}

/* A new entry for the size bytes at base, no page pending yet: its id, 0 if
   there is no room. Lock held. */
static uint32_t pend_add(uint8_t *base, uint64_t off, uint64_t size, uint32_t pool,
                         uint32_t serial)
{
    uint32_t pages = (uint32_t)((((uintptr_t)base & 0xFFF) + size + 0xFFF) >> 12);
    uint32_t words = (pages + 63) / 64;
    if (words > PEND_WORDS - g_pend_used) {
        pend_pack();
    }
    if (words > PEND_WORDS - g_pend_used || g_pend_n == PEND_MAX) {
        return 0;
    }
    if (++g_pend_last_id == 0) {
        g_pend_last_id = 1;
    }
    memset(&g_pend_bits[g_pend_used], 0, words * sizeof(g_pend_bits[0]));
    g_pend[g_pend_n++] = (PendTex){.base = base,
                                   .off = off,
                                   .size = size,
                                   .id = g_pend_last_id,
                                   .pool = pool,
                                   .serial = serial,
                                   .word0 = g_pend_used,
                                   .words = words,
                                   .pages = pages};
    g_pend_used += words;
    return g_pend_last_id;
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

static bool nocpu_pool_has(uint32_t pool, uint32_t serial)
{
    bool has = false;
    if (COUNTED(g_hidden_tex)) {
        o2n_spin_lock(&g_hidden_lock);
        for (uint32_t i = 0; i < g_hidden_n && !has; i++) {
            has = g_hidden[i].pool == pool && g_hidden[i].serial == serial;
        }
        o2n_spin_unlock(&g_hidden_lock);
    }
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

/* The pool is finalized: what was converted in it goes back to Switch 2
   order. On the console its memory keeps its bytes, and a game may make a
   pool and textures over them again without writing anything. Those are
   converted again at init, which would swap converted data back. What the
   swap never reached stays as it is: pages not mapped or given back, and
   pages still pending. A page the GPU wrote is swapped as well; the next
   conversion undoes that. Service thread, once the pool's GPU blocks are gone
   and before its memory is hashed or given back (fin_keep); the sweep is on
   this thread too, so none is under way. */
void o2n_nvn_nocpu_pool_gone(uint32_t slot)
{
    const NvnPoolHost *h = pool_at(slot);
    if (!h || !COUNTED(g_hidden_tex)) {
        return;
    }
    uint8_t *mem = h->cpu;
    uint32_t serial = h->serial, kept = 0;
    uint64_t bytes = 0;
    o2n_spin_lock(&g_hidden_lock);
    for (uint32_t i = 0; i < g_hidden_n; i++) {
        const HiddenRange r = g_hidden[i];
        if (r.pool != slot || r.serial != serial) {
            g_hidden[kept++] = r;
            continue;
        }
        const PendTex *pend = NULL;
        for (uint32_t k = 0; k < g_pend_n && !pend; k++) {
            const PendTex *e = &g_pend[k];
            pend = e->pool == slot && e->serial == serial && e->off == r.off ? e : NULL;
        }
        uint32_t page = 0;
        for (uint64_t at = r.off; mem && at < r.end; page++) {
            uint64_t len = page_rest(mem + at, r.end - at);
            bool pending = pend && page < pend->pages && pend_bit(pend, page);
            if (!pending && page_mapped(mem + at)) {
                swap_through(mem + at, len);
                bytes += len;
            }
            at += len;
        }
    }
    g_hidden_n = kept;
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
        uint64_t len;
        uint8_t *p = pend_page(e, i, &len);
        if (!pend_bit(e, i) || !page_mapped(p)) {
            continue;
        }
        if (len > *budget) {
            return false;
        }
        *budget -= len;
        dcache_flush(p, len);
        if (swap_chunks(p, len)) {
            dcache_flush(p, len);
            g_pend_bits[e->word0 + i / 64] &= ~(1ull << (i % 64));
            e->left--;
            e->probes = 0;
            COUNT(g_pend_stat.late_bytes, len);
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

/* nvnTextureInitialize: converts the size bytes of storage of t, but for the
   first skip, which are levels left out (tex_cut). The id of its pending
   pages for nocpu_pend_bind, 0 if it has none. */
static uint32_t nocpu_convert(const NvnTex *t, uint64_t skip, uint64_t size)
{
    const NvnPool *p = t->pool;
    const NvnPoolHost *h = pool_host(p);
    size &= ~127ull;
    if (!h || !p->mem || !(p->flags & NVN_POOL_CPU_NO_ACCESS) || (p->flags & NVN_POOL_VIRTUAL) ||
        !asset_tex(t) || !tiled_layout(t) || skip >= size || (uint64_t)t->off > p->size ||
        size > p->size - (uint64_t)t->off) {
        return 0;
    }
    uint64_t off = (uint64_t)t->off + skip, end = (uint64_t)t->off + size;
    size = end - off;

    o2n_spin_lock(&g_hidden_lock);
    for (uint32_t i = 0; i < g_hidden_n; i++) {
        const HiddenRange *r = &g_hidden[i];
        if (r->pool == p->slot && r->serial == h->serial && off < r->end && r->off < end) {
            COUNT(g_hidden_again, 1);
            o2n_spin_unlock(&g_hidden_lock);
            return 0;
        }
    }
    if (g_hidden_n == HIDDEN_MAX) {
        hidden_compact();
    }
    if (g_hidden_n == HIDDEN_MAX) {
        o2n_spin_unlock(&g_hidden_lock);
        ONCE("NVN: more than %u textures with Switch 2 tiled data in live CPU-inaccessible "
             "pools; the next ones are not converted",
             HIDDEN_MAX);
        return 0;
    }
    g_hidden[g_hidden_n++] = (HiddenRange){p->slot, h->serial, off, end};
    /* No pending pages where the GPU makes the data: textures shaders store
       to or the decoder writes, and pools that can give memory back. */
    uint32_t id = 0;
    if (!(p->flags & (NVN_POOL_COMPRESSIBLE | NVN_POOL_PHYSICAL)) &&
        !(t->flags & (NVN_TEX_IMAGE | NVN_TEX_VIDEO_DECODE))) {
        id = pend_add(p->mem + off, off, size, p->slot, h->serial);
        if (!id) {
            COUNT(g_pend_stat.full, 1);
        }
    }
    o2n_spin_unlock(&g_hidden_lock);

    uint8_t *mem = p->mem + off;
    uint64_t converted = 0;
    /* Is there any data yet? The log counts textures whose first page is 0. */
    bool zero = !page_mapped(mem) || all_zero(mem, page_rest(mem, size));
    uint64_t bits = 0; /* the pending pages of one word */
    uint32_t page = 0, left = 0;
    for (uint64_t at = 0; at < size; page++) {
        uint64_t len = page_rest(mem + at, size - at);
        bool changed = false;
        if (page_mapped(mem + at)) {
            changed = swap_through(mem + at, len);
            converted += len;
        }
        at += len;
        if (id && !changed) {
            bits |= 1ull << (page % 64);
            left++;
        }
        if (bits && (page % 64 == 63 || at >= size)) {
            /* The entry is looked up each time: it may have gone (a GPU
               write, a finalize) and its words may have moved. */
            o2n_spin_lock(&g_hidden_lock);
            const PendTex *e = pend_find(id);
            if (e) {
                g_pend_bits[e->word0 + page / 64] |= bits;
            }
            o2n_spin_unlock(&g_hidden_lock);
            bits = 0;
        }
    }
    if (id) {
        o2n_spin_lock(&g_hidden_lock);
        PendTex *e = pend_find(id);
        if (e && left) {
            e->left = left;
            e->ready = true;
            __atomic_store_n(&g_pend_any, 1, __ATOMIC_RELAXED);
            COUNT(g_pend_stat.made, 1);
        } else if (e) {
            pend_remove((uint32_t)(e - g_pend));
            id = 0;
        }
        o2n_spin_unlock(&g_hidden_lock);
    }

    uint64_t lost = o2n_nvn_lost_zero(mem, size);
    static uint32_t lost_lines;
    if (lost && __atomic_fetch_add(&lost_lines, 1, __ATOMIC_RELAXED) < 64) {
        O2N_ERR("NVN: a texture (format 0x%x, %dx%d, pool %u + 0x%lx, 0x%lx bytes) reads zero "
                "over %lu KiB that a reclaim gave back from data a finalized pool left",
                t->format, t->width, t->height, p->slot, (unsigned long)off, (unsigned long)size,
                (unsigned long)(lost >> 10));
    }
    uint64_t count = COUNT(g_hidden_tex, 1), total = COUNT(g_hidden_bytes, converted);
    uint64_t zeros = COUNT(g_hidden_zero, zero);
    if (count <= TILED_LINES || (count & (count - 1)) == 0) {
        O2N_INFO("NVN: texture %lu with Switch 2 tiled data in a CPU-inaccessible pool (format "
                 "0x%x, %dx%d, pool %u + 0x%lx, 0x%lx bytes%s) converted at "
                 "nvnTextureInitialize (%lu MiB so far; %lu over storage done before, %lu whose "
                 "first page read 0)",
                 (unsigned long)count, t->format, t->width, t->height, p->slot,
                 (unsigned long)off, (unsigned long)size,
                 zero ? ", first page 0: data not there yet?" : "", (unsigned long)(total >> 20),
                 (unsigned long)COUNTED(g_hidden_again), (unsigned long)zeros);
    }
    return id;
}

/* The GPU or the runtime writes t as a texture, and tiles it itself (copies,
   clears, resolves, WriteTexels). */
static void tex_gpu_written(const NvnTex *t, const char *how)
{
    tiled_drop(t, true);
    nocpu_pend_tex_gone(t, true);
    if (!t || !asset_tex(t)) {
        return;
    }
    uint32_t count = watch_count();
    for (uint32_t i = 0; i < count; i++) {
        WatchTex *w = watch_at(i);
        if (w && w->tex == t->slot && watch_set(w, WATCH_TEX_WRITE) && i < WATCH_LINES) {
            O2N_INFO("NVN: watched texture %u: written by %s", t->slot, how);
        }
    }
}

/* Status thread: how the late data went, when there is news. */
static void pend_summary(bool final)
{
    static uint64_t seen;
    uint64_t made = COUNTED(g_pend_stat.made), late = COUNTED(g_pend_stat.late),
             bytes = COUNTED(g_pend_stat.late_bytes), gave_up = COUNTED(g_pend_stat.gave_up),
             pages = COUNTED(g_pend_stat.gave_up_pages), stopped = COUNTED(g_pend_stat.stopped),
             full = COUNTED(g_pend_stat.full);
    uint64_t sum = made + late + bytes + gave_up + stopped + full; /* they only grow */
    if ((!made && !full) || (!final && sum == seen)) {
        return;
    }
    seen = sum;
    o2n_spin_lock(&g_hidden_lock);
    uint32_t waiting = g_pend_n;
    o2n_spin_unlock(&g_hidden_lock);
    O2N_INFO("NVN: Switch 2 tiled textures with pages the exchange left unchanged at "
             "nvnTextureInitialize (no data yet?): %lu; their data arrived and was converted "
             "later in %lu (%lu KiB), still unchanged after %u submits in %lu (%lu pages), "
             "stopped by a GPU write or finalize in %lu, still waiting %u%s",
             (unsigned long)made, (unsigned long)late, (unsigned long)(bytes >> 10), PEND_PROBES,
             (unsigned long)gave_up, (unsigned long)pages, (unsigned long)stopped, waiting,
             full ? "; the table was full for some" : "");
}

/* Status thread: what o2n_nvn_nocpu_pool_gone put back, when it did. */
static void back_summary(bool final)
{
    static uint64_t seen;
    o2n_spin_lock(&g_hidden_lock);
    uint64_t bytes = g_hidden_back_bytes;
    uint32_t pools = g_hidden_back_pools;
    o2n_spin_unlock(&g_hidden_lock);
    if (bytes && (final || bytes != seen)) {
        O2N_INFO("NVN: Switch 2 tiled textures in CPU-inaccessible pools put back in the Switch 2 "
                 "order when their pool was finalized: %lu KiB in %u pools",
                 (unsigned long)(bytes >> 10), pools);
    }
    seen = bytes;
}

/* Status thread: checks the watched textures and writes the summaries of
   these three sections. copy reads memory that may fault (NULL: there is no
   safe way, so none is read). final: at the stop. */
void o2n_nvn_pkg_status(bool final, int (*copy)(void *dst, const void *src, size_t n))
{
    static uint32_t events_seen = UINT32_MAX;
    static uint64_t waits_seen;
    O2nCommit *c = &g_o2n_commit;
    uint32_t tick = COUNT(g_watch_ticks, 1), count = watch_count();
    uint64_t waits = __atomic_load_n(&c->oom_waits, __ATOMIC_ACQUIRE);
    /* No game memory is read while memory is short: a read that faults goes
       into the exception entry, one thread at a time. A game thread in there
       that waits for memory waits for this thread to find some, and this
       thread would wait for it. So not when one waits, waited since the last
       check, or little is free (at the stop only the first counts). What is
       skipped has its turn at the next status. */
    u64 used = 0, total = 0;
    svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
    bool calm = waits == waits_seen && total >= used + O2N_RPACE_LOW;
    waits_seen = waits;
    for (uint32_t i = 0; copy && (final || calm) && i < count; i++) {
        if (__atomic_load_n(&c->oom_want, __ATOMIC_ACQUIRE) ||
            __atomic_load_n(&c->oom_waits, __ATOMIC_ACQUIRE) != waits) {
            break;
        }
        WatchTex *w = watch_at(i);
        if (w && w->cpu && watch_pool_alive(w) && watch_readable(w)) {
            watch_check(w, i, final ? "at the stop" : "status check", tick, copy);
        }
    }
    uint32_t events = COUNTED(g_watch_events);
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

/* The recorder (o2n/nvn_cmd.h) times the game's memory callbacks with this. */
static uint64_t cb_clock(void)
{
    return armGetSystemTick();
}

static bool nvnDeviceInitialize(NvnDev *d, const NvnDevBuilder *b)
{
    FIRST("nvnDeviceInitialize");
    o2n_memset(d, 0, sizeof(*d));
    d->magic = NVN_DEV_MAGIC;
    d->flags = b->flags;
    g_nvn.origin = d->origin = NVN_ORIGIN_LOWER_LEFT;
    g_nvn.depth = d->depth = NVN_DEPTH_NEAR_IS_MINUS_W;
    g_o2n_nvn_cb_clock = cb_clock;
    O2N_INFO("NVN: device initialized (flags 0x%x); the deko3d device is made at first use",
             b->flags);
    return true;
}

static void nvnDeviceFinalize(NvnDev *d)
{
    FIRST("nvnDeviceFinalize");
    d->magic = 0;
}

static void nvnDeviceGetInteger(const NvnDev *d, int what, int *out)
{
    (void)d;
    int32_t v = 0;
    if (o2n_nvn_device_info((uint32_t)what, &v)) {
        O2N_DEBUG("NVN: nvnDeviceGetInteger 0x%x -> %d", what, v);
    } else {
        O2N_ERR("NVN: nvnDeviceGetInteger item 0x%x has no answer here; returning 0", what);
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

static void nvnDeviceSetWindowOriginMode(NvnDev *d, int m)
{
    FIRST("nvnDeviceSetWindowOriginMode");
    d->origin = (uint32_t)m;
    if (!device_mode(&g_nvn.origin, (uint32_t)m)) {
        ONCE("NVN: window origin mode changed to %d after the deko3d device was made; ignored",
             m);
    }
}

static void nvnDeviceSetDepthMode(NvnDev *d, int m)
{
    FIRST("nvnDeviceSetDepthMode");
    d->depth = (uint32_t)m;
    if (!device_mode(&g_nvn.depth, (uint32_t)m)) {
        ONCE("NVN: depth mode changed to %d after the deko3d device was made; ignored", m);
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
    NOTE_ONCE("NVN: FinalizeCommandHandle: nothing to release (replay is synchronous)");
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
    o2n_memset(q, 0, sizeof(*q));
    ensure_device();
    uint32_t slot = take_slot(&g_nvn.queues[0].used, sizeof(g_nvn.queues[0]), NVN_MAX_QUEUES);
    if (!slot) {
        O2N_ERR("NVN: more than %u queues", NVN_MAX_QUEUES);
        return false;
    }
    NvnCall c = {.op = NC_QUEUE_INIT, .a = {slot, b->flags}};
    if (rpc(&c)) {
        g_nvn.queues[slot - 1].used = 0;
        return false;
    }
    *q = (NvnQueue){.magic = NVN_QUEUE_MAGIC, .slot = slot, .dev = b->dev};
    O2N_INFO("NVN: queue %u up (flags 0x%x, command memory 0x%x, control 0x%x, compute 0x%x)",
             slot, b->flags, b->cmd_size, b->ctl_size, b->comp_size);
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

/* A handle that does not name a control list of ours: the replay will drop
   it as "list broken", this names the caller. */
static void submit_check(const NvnQueue *q, int n, const uint64_t *h, const void *caller)
{
    static uint32_t lines;
    for (int i = 0; i < n && __atomic_load_n(&lines, __ATOMIC_RELAXED) < 4; i++) {
        uint64_t word = h[i] && !(h[i] & 7) ? *(const uint64_t *)(uintptr_t)h[i] : 0;
        uint64_t kind = word >> 62;
        if (word && kind != O2N_NVN_CTL_PIECE && kind != O2N_NVN_CTL_LINK &&
            __atomic_fetch_add(&lines, 1, __ATOMIC_RELAXED) < 4) {
            O2N_ERR("NVN: nvnQueueSubmitCommands(queue %u, handle %d of %d = 0x%lx): word 0x%lx is "
                    "not a command list of the runtime's; called from 0x%lx",
                    q->slot, i, n, (unsigned long)h[i], (unsigned long)word,
                    (unsigned long)(uintptr_t)caller);
        }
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
    if (__atomic_load_n(&g_defer_used, __ATOMIC_RELAXED)) {
        for (int i = 0; i < n; i++) {
            defer_snapshot(h[i]);
        }
    }
    uint64_t flags = pgate_submit_flags();
    ft_ev(FT_SUBMIT, (uint32_t)n, (uint32_t)flags);
    NvnCall c = {.op = NC_SUBMIT, .a = {slot, (uint64_t)n, flags}, .p = {h}};
    post_or_run(&c, h, (uint32_t)n, 0);
}

/* Every submit goes to the GPU by itself. */
static void nvnQueueFlush(NvnQueue *q)
{
    (void)q;
}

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
    note_thread(&g_o2n_feed_tls, &g_nvn_feed.feed_tid);
    uint64_t since = __atomic_exchange_n(&g_feed_ret, 0, __ATOMIC_ACQ_REL);
    if (since) {
        uint64_t gap = armGetSystemTick() - since;
        __atomic_add_fetch(&g_nvn_feed.fences, 1, __ATOMIC_RELAXED);
        __atomic_add_fetch(&g_nvn_feed.gap_ticks, gap, __ATOMIC_RELAXED);
        __atomic_add_fetch(&g_nvn_feed.bins[wait_bin(gap)], 1, __ATOMIC_RELAXED);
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

static bool nvnSyncInitialize(NvnSync *s, void *d)
{
    (void)d;
    FIRST("nvnSyncInitialize");
    uint32_t slot = take_slot(&g_nvn.syncs[0].used, sizeof(g_nvn.syncs[0]), NVN_MAX_SYNCS);
    if (!slot) {
        ONCE("NVN: more than %u syncs", NVN_MAX_SYNCS);
        return false;
    }
    /* Nothing of the sync that had the slot before. posted and done count on. */
    NvnSyncHost *h = &g_nvn.syncs[slot - 1];
    h->state = 0;
    h->present_at = 0;
    o2n_memset(&h->fence, 0, sizeof(h->fence));
    __atomic_store_n(&h->wsem, NULL, __ATOMIC_RELAXED);
    __atomic_store_n(&h->psem, NULL, __ATOMIC_RELAXED);
    __atomic_store_n(&h->cmd_fenced, 0u, __ATOMIC_RELEASE);
    *s = (NvnSync){.magic = NVN_SYNC_MAGIC, .slot = slot};
    return true;
}

static void clear_if(uint32_t *slot, uint32_t was)
{
    __atomic_compare_exchange_n(slot, &was, 0u, false, __ATOMIC_RELAXED, __ATOMIC_RELAXED);
}

static void nvnSyncFinalize(NvnSync *s)
{
    uint32_t slot = sync_slot(s);
    if (slot) {
        clear_if(&g_nvn_fa_slot, slot);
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

/* nvnSyncWait for a window texture (state 3): until present present_at has
   run. Here in the game's thread, as the console's driver waits for the
   display, so that the mailbox is free for other threads. -1: the sync was
   fenced meanwhile, and the wait is for that fence. */
static int present_sync_wait(NvnSyncHost *h, uint64_t timeout)
{
    uint32_t *run = &g_nvn_post.presents_run;
    uint32_t at = __atomic_load_n(&h->present_at, __ATOMIC_RELAXED);
    uint64_t start = armGetSystemTick();
    bool slept = false;
    int result;
    for (;;) {
        uint32_t now = __atomic_load_n(run, __ATOMIC_ACQUIRE);
        if ((int32_t)(now - at) >= 0) {
            sync_leave_present(h, 2);
            result = slept ? NVN_SYNC_CONDITION_SATISFIED : NVN_SYNC_ALREADY_SIGNALED;
            break;
        }
        if (__atomic_load_n(&h->state, __ATOMIC_ACQUIRE) != 3) {
            result = -1;
            break;
        }
        if (o2n_gfx_stuck()) {
            result = NVN_SYNC_FAILED;
            break;
        }
        uint64_t spent = armTicksToNs(armGetSystemTick() - start);
        if (spent >= timeout) {
            result = NVN_SYNC_TIMEOUT_EXPIRED;
            break;
        }
        slept = true;
        o2n_gfx_kick();
        wait_word(run, now, timeout - spent);
    }
    if (slept) {
        uint64_t took = armGetSystemTick() - start;
        __atomic_fetch_add(&g_nvn_wait_ticks[0], took, __ATOMIC_RELAXED);
        __atomic_fetch_add(&g_nvn_acquire_wait_ticks, took, __ATOMIC_RELAXED);
        __atomic_fetch_add(&g_nvn_acquire_waits, 1, __ATOMIC_RELAXED);
    }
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
   writes under the sequence count wseq (odd meanwhile). */
typedef struct {
    GpuFence last, prev;
    /* prev is older work on the same queue, and the queue has no newer fence
       of another sync than last. */
    bool in_row;
} SyncFences;

/* False if it kept changing; then nothing is known. */
static bool sync_fences(const NvnSyncHost *h, SyncFences *f)
{
    for (int tries = 0; tries < 8; tries++) {
        uint32_t seq = __atomic_load_n(&h->wseq, __ATOMIC_ACQUIRE);
        if (seq & 1u) {
            continue;
        }
        f->last.word = __atomic_load_n(&h->wsem, __ATOMIC_RELAXED);
        f->last.value = __atomic_load_n(&h->wval, __ATOMIC_RELAXED);
        f->prev.word = __atomic_load_n(&h->psem, __ATOMIC_RELAXED);
        f->prev.value = __atomic_load_n(&h->pval, __ATOMIC_RELAXED);
        uint32_t pub = __atomic_load_n(&h->wpub, __ATOMIC_RELAXED);
        uint32_t queue = __atomic_load_n(&h->wq, __ATOMIC_RELAXED);
        uint32_t prev_queue = __atomic_load_n(&h->pq, __ATOMIC_RELAXED);
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (__atomic_load_n(&h->wseq, __ATOMIC_RELAXED) == seq) {
            f->in_row = queue < NVN_MAX_QUEUES && prev_queue == queue &&
                        pub == __atomic_load_n(&g_nvn_sync_pub[queue], __ATOMIC_ACQUIRE);
            return true;
        }
    }
    return false;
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
    uint32_t want = __atomic_add_fetch(&g_nvn_ts_want, 1u, __ATOMIC_ACQ_REL);
    o2n_gfx_kick();
    uint32_t done = __atomic_load_n(&g_nvn_ts_done, __ATOMIC_ACQUIRE);
    while ((int32_t)(done - want) < 0 && !o2n_gfx_stuck()) {
        wait_word(&g_nvn_ts_done, done, UINT64_MAX);
        done = __atomic_load_n(&g_nvn_ts_done, __ATOMIC_ACQUIRE);
    }
}

/* gpu_frame_ahead answered the wait on sync slot before its fence f passed.
   Service calls that could touch that work wait for f first (nvn_dk.c
   frame_ahead_settle). The game reads that frame's timestamps a frame
   later. */
static void frame_ahead_answered(uint32_t slot, GpuFence f)
{
    uint32_t seq = __atomic_load_n(&g_nvn_fa_seq, __ATOMIC_RELAXED);
    __atomic_store_n(&g_nvn_fa_seq, seq + 1u, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    __atomic_store_n(&g_nvn_fa_sem, f.word, __ATOMIC_RELAXED);
    __atomic_store_n(&g_nvn_fa_val, f.value, __ATOMIC_RELAXED);
    __atomic_store_n(&g_nvn_fa_seq, seq + 2u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_nvn_fa_pending, slot, __ATOMIC_RELEASE);
    __atomic_add_fetch(&g_nvn_fa_answers, 1, __ATOMIC_RELAXED);
    o2n_gfx_kick();
}

/* nvnSyncWait for a fence queued on a queue, in the game's own thread, as in
   the console's driver: a wait in the service thread would keep the mailbox,
   and with it the replay and every other thread's calls. First the fence has
   to be run by the service thread, which wakes us then; after that its
   GPU semaphore is looked at, one priority step up (o2n_gfx_boost).
   gpu_frame_ahead: the frame sync's wait on the thread that takes the window
   textures ends sooner, when the fence is with the GPU and the one before
   it (the last frame's) has passed. The game then builds its next frame
   while the GPU draws this one, but is never more than one frame ahead.
   *waited: this thread had to wait. -1: not a sync for this (a fence in a
   command buffer, none yet, a window texture): ask the service thread. */
static int sync_wait_here(uint32_t slot, uint64_t timeout, bool *waited)
{
    NvnSyncHost *h = &g_nvn.syncs[slot - 1];
    const bool may_lead = __atomic_load_n(&g_nvn_fa_on, __ATOMIC_RELAXED) &&
                          slot == __atomic_load_n(&g_nvn_fa_slot, __ATOMIC_RELAXED) &&
                          tls_self() == __atomic_load_n(&g_nvn_feed.win_tls, __ATOMIC_RELAXED);
    uint64_t start = armGetSystemTick();
    int32_t boosted = -1;
    bool counted = false, ahead = false;
    SyncFences f;
    int result = -1;
    for (;;) {
        if (__atomic_load_n(&h->cmd_fenced, __ATOMIC_ACQUIRE)) {
            break;
        }
        uint32_t done = __atomic_load_n(&h->done, __ATOMIC_ACQUIRE);
        bool queued = (int32_t)(__atomic_load_n(&h->posted, __ATOMIC_ACQUIRE) - done) > 0;
        if (!queued) {
            if (__atomic_load_n(&h->state, __ATOMIC_ACQUIRE) != 1 || !sync_fences(h, &f) ||
                !f.last.word) {
                break;
            }
            bool passed = gpu_passed(f.last);
            ahead = !passed && may_lead && f.prev.word && f.in_row && gpu_passed(f.prev);
            if (passed || ahead) {
                result = *waited ? NVN_SYNC_CONDITION_SATISFIED : NVN_SYNC_ALREADY_SIGNALED;
                break;
            }
            if (may_lead && f.prev.word && !counted) {
                counted = true;
                __atomic_add_fetch(f.in_row ? &g_nvn_fa_prev_waits : &g_nvn_fa_later, 1,
                                   __ATOMIC_RELAXED);
            }
        }
        if (o2n_gfx_stuck()) {
            result = NVN_SYNC_FAILED;
            break;
        }
        uint64_t spent = armTicksToNs(armGetSystemTick() - start);
        if (spent >= timeout) {
            result = NVN_SYNC_TIMEOUT_EXPIRED;
            break;
        }
        uint64_t left = timeout - spent;
        *waited = true;
        if (!queued && spent < SYNC_SPIN_NS) {
            __asm__ volatile("yield");
            continue;
        }
        if (boosted < 0) {
            boosted = o2n_gfx_boost();
        }
        if (queued) {
            o2n_gfx_kick();
            wait_word(&h->done, done, left);
        } else {
            svcSleepThread((s64)(left < SYNC_LOOK_NS ? left : SYNC_LOOK_NS));
        }
    }
    o2n_gfx_unboost(boosted);
    if (*waited) {
        __atomic_fetch_add(&g_nvn_wait_ticks[0], armGetSystemTick() - start, __ATOMIC_RELAXED);
    }
    if (ahead) {
        frame_ahead_answered(slot, f.last);
    } else if (result == NVN_SYNC_ALREADY_SIGNALED || result == NVN_SYNC_CONDITION_SATISFIED) {
        timestamps_wait();
    }
    return result;
}

/* nvnSyncWait through the service thread. In slices of a few ms, so that
   other threads get the mailbox between them: one of them may have to signal
   this sync. The time is measured, since the service thread may answer a
   slice early while work is queued (o2n_nvn_serve_early). */
static int sync_wait_service(uint32_t slot, uint64_t timeout, bool ahead, bool waited)
{
    uint64_t start = armGetSystemTick();
    uint64_t slice = 0; /* the first call only looks */
    for (bool first = true;; first = false) {
        NvnCall c = {.op = NC_SYNC_POLL, .a = {slot, slice, ahead}};
        uint32_t r = rpc(&c);
        if (r == NVN_SYNC_ALREADY_SIGNALED) {
            return first && !waited ? NVN_SYNC_ALREADY_SIGNALED : NVN_SYNC_CONDITION_SATISFIED;
        }
        if (r != NVN_SYNC_TIMEOUT_EXPIRED) {
            return NVN_SYNC_FAILED;
        }
        uint64_t spent = armTicksToNs(armGetSystemTick() - start);
        if (spent >= timeout) {
            return NVN_SYNC_TIMEOUT_EXPIRED;
        }
        uint64_t left = timeout - spent;
        slice = left < NVN_WAIT_SLICE_NS ? left : NVN_WAIT_SLICE_NS;
    }
}

static int sync_wait(const NvnSync *s, uint64_t timeout)
{
    uint32_t slot = sync_slot(s);
    if (!slot) {
        return NVN_SYNC_FAILED;
    }
    NvnSyncHost *h = &g_nvn.syncs[slot - 1];
    if (__atomic_load_n(&h->state, __ATOMIC_ACQUIRE) == 3) {
        int result = present_sync_wait(h, timeout);
        if (result >= 0) {
            return result;
        }
    }
    /* gpu_sync_ahead (nvn_dk.c sync_poll): in a frame that is not shown, a
       wait for a fence of a shown frame may end before the GPU has passed
       it. The service thread decides that. */
    bool ahead = pgate_frame() == 2;
    bool waited = false;
    if (!ahead || !__atomic_load_n(&h->ahead, __ATOMIC_ACQUIRE)) {
        uint64_t start = armGetSystemTick();
        int result = sync_wait_here(slot, timeout, &waited);
        if (result >= 0) {
            return result;
        }
        if (waited) { /* the sync changed meanwhile: go on with the time left */
            uint64_t spent = armTicksToNs(armGetSystemTick() - start);
            timeout = spent < timeout ? timeout - spent : 0;
        }
    }
    return sync_wait_service(slot, timeout, ahead, waited);
}

/* A wait for a window texture ended at tick `end` after `took`. */
static void feed_window_waited(uint64_t end, uint64_t took)
{
    note_thread(&g_nvn_feed.win_tls, &g_nvn_feed.win_tid);
    __atomic_add_fetch(&g_nvn_feed.win_bins[wait_bin(took)], 1, __ATOMIC_RELAXED);
    __atomic_add_fetch(&g_nvn_feed.win_ticks, took, __ATOMIC_RELAXED);
    g_win_dur = took;
    __atomic_store_n(&g_win_ret, end, __ATOMIC_RELEASE);
}

/* A wait for a fence of sync slot ended at tick `end` after `took`. */
static void feed_fence_waited(uint32_t slot, uint64_t end, uint64_t took)
{
    /* The window texture thread's first one after its window wait: from that
       to this the game decides its frame rate (ctl_bins). */
    uint64_t window = __atomic_load_n(&g_win_ret, __ATOMIC_ACQUIRE);
    if (window && tls_self() == __atomic_load_n(&g_nvn_feed.win_tls, __ATOMIC_RELAXED)) {
        static const uint16_t upto[7] = {250, 300, 320, 330, 340, 400, 500}; /* 0.1 ms */
        __atomic_store_n(&g_win_ret, 0, __ATOMIC_RELAXED);
        uint64_t tenths = armTicksToNs(end - window) / 100000u;
        uint32_t bin = 0;
        while (bin < 7 && tenths >= upto[bin]) {
            bin++;
        }
        __atomic_add_fetch(&g_nvn_feed.ctl_bins[bin], 1, __ATOMIC_RELAXED);
        uint32_t at = g_ctl_n++ % 8;
        g_ctl_t[at] = end - window;
        g_ctl_w[at] = g_win_dur;
    }
    __atomic_add_fetch(&g_sw_ticks[slot - 1], took, __ATOMIC_RELAXED);
    if (slot == __atomic_load_n(&g_feed_slot, __ATOMIC_RELAXED)) {
        note_thread(&g_nvn_feed.wait_tls, &g_nvn_feed.wait_tid);
        __atomic_store_n(&g_feed_ret, end, __ATOMIC_RELEASE);
        __atomic_add_fetch(&g_nvn_feed.waits, 1, __ATOMIC_RELAXED);
        __atomic_add_fetch(&g_nvn_feed.wait_ticks, took, __ATOMIC_RELAXED);
    }
}

static int nvnSyncWait(const NvnSync *s, uint64_t timeout)
{
    uint32_t slot = sync_slot(s), state = 0;
    if (slot) {
        const NvnSyncHost *h = &g_nvn.syncs[slot - 1];
        uint32_t queued = __atomic_load_n(&h->posted, __ATOMIC_ACQUIRE) -
                          __atomic_load_n(&h->done, __ATOMIC_ACQUIRE);
        uint64_t ms = timeout / 1000000u;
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
    NvnCall c = {.op = NC_POOL_BLOCK, .a = {slot, what}};
    rpc(&c);
}

static bool nvnMemoryPoolInitialize(NvnPool *p, const NvnPoolBuilder *b)
{
    FIRST("nvnMemoryPoolInitialize");
    o2n_memset(p, 0, sizeof(*p));
    uint32_t slot = take_slot(&g_nvn.pools[0].used, sizeof(g_nvn.pools[0]), NVN_MAX_POOLS);
    if (!slot) {
        O2N_ERR("NVN: more than %u memory pools", NVN_MAX_POOLS);
        return false;
    }
    uint32_t top = __atomic_load_n(&g_nvn.pools_top, __ATOMIC_RELAXED);
    while (top < slot && !__atomic_compare_exchange_n(&g_nvn.pools_top, &top, slot, true,
                                                      __ATOMIC_RELEASE, __ATOMIC_RELAXED)) {
    }
    const uint32_t flags = b->flags;
    const bool is_virtual = flags & NVN_POOL_VIRTUAL;

    /* Field by field: some belong to the service thread, and its lists of
       blocks are empty already. */
    NvnPoolHost *h = &g_nvn.pools[slot - 1];
    h->flags = flags;
    h->cpu = b->mem;
    h->size = b->size;
    h->lr = (uint64_t)(uintptr_t)__builtin_return_address(0);
    h->mb = NULL;
    h->gpu = 0;
    h->vp = NULL;
    h->vpend = 0;
    h->vraw = 0;
    h->vwin[0] = h->vwin[1] = h->vbig = 0;
    h->alias = 0;
    h->alias_off = 0;
    h->gb_bytes = 0;
    h->cut_lo = h->cut_hi = 0;
    h->warned = h->cmdmem = false;
    h->serial++;
    __atomic_store_n(&h->state, 0, __ATOMIC_RELEASE);
    *p = (NvnPool){
        .magic = NVN_POOL_MAGIC, .flags = flags, .mem = b->mem, .size = b->size, .slot = slot};
    cpu_span_note(slot, is_virtual ? NULL : b->mem, b->size);
    O2N_INFO("NVN: memory pool %u: 0x%lx bytes at 0x%lx, flags 0x%x%s", slot,
             (unsigned long)b->size, (unsigned long)(uintptr_t)b->mem, flags,
             is_virtual ? " (virtual: its GPU range comes at first use)" : "");
    if (!is_virtual) {
        o2n_nvn_drop_check(slot, flags, b->mem, b->size);
    }

    /* Large pools for render targets, or behind virtual pools, that the CPU
       may not touch: memory the game never wrote goes back to the system
       until the GPU needs it (o2n/giveback.h). */
    bool give_back = (flags & NVN_POOL_CPU_NO_ACCESS) &&
                     (flags & (NVN_POOL_COMPRESSIBLE | NVN_POOL_PHYSICAL)) &&
                     !(flags & (NVN_POOL_VIRTUAL | NVN_POOL_SHADER_CODE)) && b->mem &&
                     b->size >= 0x400000u;
    if (give_back) {
        pool_block_call(slot, POOL_GIVE_BACK);
    } else if (o2n_nvn_premap_candidate(flags, (uintptr_t)b->mem, b->size, O2N_NVN_PREMAP_CAP) &&
               !o2n_nvn_may_drop((uintptr_t)b->mem) && o2n_nvn_premap_offer()) {
        pool_block_call(slot, POOL_PREMAP); /* only with gpu_pool_premap */
    }
    return true;
}

/* Whether the service thread has anything to do for a pool that goes: GPU
   blocks, windows of virtual pools that may show its pages (any mapped run
   may), memory given back, data to be remembered or put back in the Switch
   2's order. */
static bool pool_needs_service(const NvnPoolHost *h, uint32_t slot)
{
    return pool_whole(h) || __atomic_load_n(&h->premap, __ATOMIC_ACQUIRE) ||
           __atomic_load_n(&h->win, __ATOMIC_ACQUIRE) || h->alias ||
           __atomic_load_n(&g_nvn_vp_runs, __ATOMIC_RELAXED) ||
           __atomic_load_n(&h->gb_bytes, __ATOMIC_ACQUIRE) ||
           o2n_nvn_fin_drop_wanted(h->flags, h->cpu, h->size) || nocpu_pool_has(slot, h->serial);
}

static void nvnMemoryPoolFinalize(NvnPool *p)
{
    FIRST("nvnMemoryPoolFinalize");
    NvnPoolHost *h = pool_host(p);
    if (!h) {
        return;
    }
    if (pool_needs_service(h, p->slot)) {
        pool_block_call(p->slot, POOL_DESTROY);
    }
    nocpu_pend_pool_gone(p->slot); /* what is pending without a service call */
    __atomic_store_n(&h->used, 0, __ATOMIC_RELEASE);
    p->magic = 0;
}

GETTER(nvnMemoryPoolMap, NvnPool, void *, o ? o->mem : NULL)
GETTER(nvnMemoryPoolGetFlags, NvnPool, int, o ? (int)o->flags : 0)

static void nvnMemoryPoolFlushMappedRange(const NvnPool *p, int64_t off, size_t n)
{
    watch_flushed(p, off, n);
    tiled_flush(p, off, n);
    cache_flush(p, off, n);
}

static void nvnMemoryPoolInvalidateMappedRange(const NvnPool *p, int64_t off, size_t n)
{
    cache_flush(p, off, n);
}

static uint64_t nvnMemoryPoolGetBufferAddress(const NvnPool *p)
{
    uint64_t gpu = pool_gpu(p);
    if (gpu) {
        const NvnPoolHost *h = pool_host(p);
        if (h && (h->flags & NVN_POOL_VIRTUAL)) {
            /* The game can add any offset to it: have all runs mapped, those
               to come too. */
            slot_range_addr(p->slot, 0, h->size, false);
        }
        return gpu;
    }
    unsigned long caller = (unsigned long)(uintptr_t)__builtin_return_address(0);
    if (p && p->magic != NVN_POOL_MAGIC) {
        /* Not wrong: engines ask this of a pool object to see whether it is
           initialized. */
        static uint32_t asked;
        if (__atomic_fetch_add(&asked, 1, __ATOMIC_RELAXED) < 2) {
            O2N_INFO("NVN: nvnMemoryPoolGetBufferAddress of a pool not initialized yet: 0 (called "
                     "from 0x%lx)",
                     caller);
        }
    } else {
        static uint32_t failed;
        if (__atomic_fetch_add(&failed, 1, __ATOMIC_RELAXED) < 4) {
            O2N_ERR("NVN: nvnMemoryPoolGetBufferAddress: pool %u (flags 0x%x) has no GPU address; "
                    "called from 0x%lx",
                    p ? p->slot : 0, p ? p->flags : 0, caller);
        }
    }
    return 0;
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
    if (buf->magic == NVN_BUF_MAGIC) {
        NvnCensus *k = nvn_census(buf->pool);
        COUNT(k->buf_freed, 1);
        COUNT(k->buf_freed_bytes, buf->size);
    }
    buf->magic = 0;
}

static uint64_t nvnBufferGetAddress(const NvnBuf *buf)
{
    uint64_t gpu = range_addr(buf->pool, buf->off, buf->size, true);
    if (!gpu) {
        ONCE("NVN: nvnBufferGetAddress: no GPU memory for a buffer (pool %u, offset 0x%lx, size "
             "0x%lx)",
             buf->pool ? buf->pool->slot : 0, (unsigned long)buf->off, (unsigned long)buf->size);
    }
    return gpu;
}

GETTER(nvnBufferGetMemoryPool, NvnBuf, const NvnPool *, o->pool)
GETTER(nvnBufferGetSize, NvnBuf, size_t, (size_t)o->size)
GETTER(nvnBufferMap, NvnBuf, void *, o->pool ? o->pool->mem + o->off : NULL)

static void nvnBufferFlushMappedRange(const NvnBuf *buf, int64_t off, size_t n)
{
    ft_count(FT_FLUSH);
    cache_flush(buf->pool, buf->off + off, n);
}

static void nvnBufferInvalidateMappedRange(const NvnBuf *buf, int64_t off, size_t n)
{
    cache_flush(buf->pool, buf->off + off, n);
}

/* --- textures ------------------------------------------------------------------------ */

static void nvnTextureBuilderSetDefaults(NvnTexBuilder *b)
{
    FIRST("nvnTextureBuilderSetDefaults");
    void *dev = b->dev; /* games set the device before the defaults */
    o2n_memset(b, 0, sizeof(*b));
    b->dev = dev;
    b->target = NVN_TARGET_2D;
    b->width = b->height = b->depth = 1;
    b->levels = 1;
}

static void nvnTextureBuilderSetDevice(NvnTexBuilder *b, void *d)
{
    b->dev = d;
}

static void nvnTextureBuilderSetFlags(NvnTexBuilder *b, int f)
{
    b->flags = (uint32_t)f;
}

static void nvnTextureBuilderSetTarget(NvnTexBuilder *b, int t)
{
    b->target = (uint32_t)t;
}

static void nvnTextureBuilderSetFormat(NvnTexBuilder *b, int f)
{
    b->format = (uint32_t)f;
}

static void nvnTextureBuilderSetWidth(NvnTexBuilder *b, int v)
{
    b->width = v;
}

static void nvnTextureBuilderSetHeight(NvnTexBuilder *b, int v)
{
    b->height = v;
}

static void nvnTextureBuilderSetDepth(NvnTexBuilder *b, int v)
{
    b->depth = v;
}

static void nvnTextureBuilderSetSize1D(NvnTexBuilder *b, int w)
{
    b->width = w;
    b->height = 1;
    b->depth = 1;
}

static void nvnTextureBuilderSetSize2D(NvnTexBuilder *b, int w, int h)
{
    b->width = w;
    b->height = h;
    b->depth = 1;
}

static void nvnTextureBuilderSetSize3D(NvnTexBuilder *b, int w, int h, int d)
{
    b->width = w;
    b->height = h;
    b->depth = d;
}

static void nvnTextureBuilderSetLevels(NvnTexBuilder *b, int v)
{
    b->levels = v;
}

static void nvnTextureBuilderSetSamples(NvnTexBuilder *b, int s)
{
    b->samples = s;
}

static void nvnTextureBuilderSetStride(NvnTexBuilder *b, int64_t s)
{
    b->stride = s;
}

static void nvnTextureBuilderSetStorage(NvnTexBuilder *b, const NvnPool *p, int64_t off)
{
    b->pool = p;
    b->off = off;
}

static void nvnTextureBuilderSetPackagedTextureLayout(NvnTexBuilder *b, const uint8_t *l)
{
    FIRST("nvnTextureBuilderSetPackagedTextureLayout");
    if (l) {
        o2n_memcpy(b->layout, l, 8);
        b->has_layout = 1;
    } else {
        b->has_layout = 0;
    }
}

static int nvnTextureBuilderGetWidth(const NvnTexBuilder *b)
{
    return b->width;
}

static int nvnTextureBuilderGetHeight(const NvnTexBuilder *b)
{
    return b->height;
}

static void tex_from_builder(NvnTex *t, const NvnTexBuilder *b)
{
    o2n_memset(t, 0, sizeof(*t));
    t->flags = b->flags;
    t->target = b->target;
    t->format = b->format;
    t->width = b->width;
    t->height = b->height;
    t->depth = b->depth;
    t->levels = b->levels;
    t->samples = b->samples;
    t->pool = b->pool;
    t->off = b->off;
    t->stride = b->stride;
    t->has_layout = b->has_layout;
    t->layout[0] = b->layout[0];
    t->layout[1] = b->layout[1];
    o2n_memcpy(t->swizzle, b->swizzle, 4);
    t->has_swizzle = b->has_swizzle;
    t->dsmode = b->dsmode;
}

static bool builder_layout(const NvnTexBuilder *b, DkImageLayout *l)
{
    ensure_device();
    NvnTex t;
    tex_from_builder(&t, b);
    return o2n_nvn_layout(&t, l);
}

static size_t nvnTextureBuilderGetStorageSize(const NvnTexBuilder *b)
{
    DkImageLayout l;
    if (!builder_layout(b, &l)) {
        return 4096; /* never 0: games allocate this from their own heaps */
    }
    return (size_t)dkImageLayoutGetSize(&l);
}

static size_t nvnTextureBuilderGetStorageAlignment(const NvnTexBuilder *b)
{
    DkImageLayout l;
    if (!builder_layout(b, &l)) {
        return 4096;
    }
    uint32_t a = dkImageLayoutGetAlignment(&l);
    return a < 512 ? 512 : a;
}

/* --- texture size (texture_size) --------------------------------------------
 *
 * The player's Texture size setting: a texture whose longest side is larger
 * is drawn from its first mip level that fits (or its last), and the memory
 * of the levels above it is given back with their data. The image the GPU
 * gets is the chain from that level on (o2n_nvn_layout_cut), at its place
 * in the storage; views and copies count levels from there
 * (o2n_nvn_view), a copy or target use of a level left out is skipped
 * (nvn_dk.c target_view), and nothing reads those bytes, so the conversion
 * from the Switch 2's tiling leaves them (nocpu_convert). The game still
 * sees the whole chain: its storage size, address and level count.
 *
 * Only for what the game loads as asset data and nothing writes: 2D textures
 * with more than one level, one sample, packaged or block compressed, in a
 * pool that is not virtual, physical or compressible, and not render targets,
 * linear, display, video or (uncompressed) shader images; and only where that
 * memory can be given back with its data (o2n_nvn_may_drop: lazy memory, or
 * the game's own with own-memory reclaims), else nothing is gained; and once
 * the boot self-test passed (nvn_selftest.c cut_test, g_nvn_cut_test). In a
 * pool the CPU may touch (a game may keep all its textures in such pools,
 * which are also shader code pools), only a texture whose data is already in
 * its storage at nvnTextureInitialize (the first bytes from the cut on are
 * mapped and not all zero): that data is converted from there on at init
 * (tiled_init), and a texture the game fills later keeps its full size, since
 * what it writes would map the given-back memory again. That case needs its
 * own self-test pass (g_nvn_cut_cpu_test). Shader code pools give textures
 * partial blocks from the cut on (nvn_dk.c tex_init), as other pools. The
 * chain's sizes must add up: the levels left out (the chain cut long) plus
 * the image from the cut on make the whole chain, at a 512-byte boundary, in
 * deko3d's plain block-linear kind. The sampler's minimum and maximum level
 * of detail then count from the cut too. Game threads. */
static uint32_t g_tex_size;
uint8_t g_nvn_cut_test, g_nvn_cut_cpu_test;

void o2n_nvn_set_texture_size(uint32_t size)
{
    g_tex_size = size;
}

uint32_t o2n_nvn_texture_size(void)
{
    return g_tex_size;
}

/* The longest side a w x h texture keeps (0: no limit). A texture 4:1 or
   longer (sky strips, gradients) is limited on its shortest side instead,
   its longest side at most 512, what 512 keeps: at 256 or 128 a 1024x128
   cloud strip would be 128x16, blocky across the sky. At 512 and above
   nothing changes. */
static uint32_t tex_limit(uint32_t w, uint32_t h)
{
    uint32_t lim = g_tex_size;
    uint32_t side = w > h ? w : h, shortest = w < h ? w : h;
    if (lim && lim < 512 && side / shortest >= 4) {
        uint64_t l = (uint64_t)lim * (side / shortest);
        lim = l > 512 ? 512 : (uint32_t)l;
    }
    return lim;
}

static uint32_t tex_cut(const NvnTex *t, const DkImageLayout *full, uint64_t *skip)
{
    *skip = 0;
    const NvnPool *p = t->pool;
    const O2nNvnFormat *f = o2n_nvn_format(t->format);
    uint32_t w = (uint32_t)(t->width > 0 ? t->width : 1);
    uint32_t h = (uint32_t)(t->height > 0 ? t->height : 1);
    uint32_t side = w > h ? w : h;
    uint32_t lim = tex_limit(w, h);
    if (!lim || side <= lim || t->target != NVN_TARGET_2D || t->levels < 2 ||
        t->samples > 1 || !f || !f->image || !p || !p->mem || t->off < 0) {
        return 0;
    }
    bool compressed = f->image >= DkImageFormat_RGB_BC1 &&
                      f->image <= DkImageFormat_RGBA_ASTC_12x12_sRGB;
    bool depth = f->image >= DkImageFormat_S8 && f->image <= DkImageFormat_ZF32_X24S8;
    if (depth || (!t->has_layout && !compressed) ||
        (t->flags & (NVN_TEX_LINEAR | NVN_TEX_LINEAR_RENDER_TARGET | NVN_TEX_COMPRESSIBLE |
                     NVN_TEX_DISPLAY | NVN_TEX_VIDEO_DECODE)) ||
        ((t->flags & NVN_TEX_IMAGE) && !compressed) ||
        ((t->flags & NVN_TEX_MINIMAL_LAYOUT) && !t->has_layout) ||
        (p->flags & (NVN_POOL_VIRTUAL | NVN_POOL_PHYSICAL | NVN_POOL_COMPRESSIBLE))) {
        return 0;
    }
    bool cpu = !(p->flags & NVN_POOL_CPU_NO_ACCESS);
    uint8_t test = __atomic_load_n(&g_nvn_cut_test, __ATOMIC_ACQUIRE);
    if (test != 3 && (test != 1 || (cpu && __atomic_load_n(&g_nvn_cut_cpu_test,
                                                           __ATOMIC_ACQUIRE) != 1) ||
                      !o2n_nvn_may_drop((uint64_t)(uintptr_t)(p->mem + t->off)))) {
        return 0;
    }
    uint32_t k = 0;
    while ((side >> k) > lim && k + 1 < (uint32_t)t->levels) {
        k++;
    }
    NvnTex head = *t;
    head.levels = (int32_t)k;
    DkImageLayout lh, lc;
    NvnTex cut = *t;
    cut.cut = (uint8_t)k;
    if (!o2n_nvn_layout(&head, &lh) || !o2n_nvn_layout_cut(&cut, &lc)) {
        return 0;
    }
    uint64_t lead = dkImageLayoutGetSize(&lh), all = dkImageLayoutGetSize(full);
    if (dkImageLayoutGetAlignment(full) != 512 || dkImageLayoutGetAlignment(&lc) != 512 ||
        (lead & 511) || lead + dkImageLayoutGetSize(&lc) != all) {
        ONCE("NVN: a %ux%u texture (format 0x%x, %d levels) keeps its full size: its levels "
             "from %u on are not laid out as a chain of their own (0x%lx + 0x%lx of 0x%lx "
             "bytes)",
             w, h, t->format, t->levels, k, (unsigned long)lead,
             (unsigned long)dkImageLayoutGetSize(&lc), (unsigned long)all);
        return 0;
    }
    if (cpu) {
        const uint8_t *kp = p->mem + t->off + lead;
        uint64_t kn = all - lead < SIG_BYTES ? all - lead : SIG_BYTES;
        if (!page_mapped(kp) || !page_mapped(kp + kn - 1) || !head_sig(kp, kn)) {
            return 0; /* filled later: what the game writes would map it again */
        }
    }
    *skip = lead;
    return k;
}

/* The game's return addresses above this entry's own (its frame records:
   the x29 chain), up to n; 0 where the chain leaves the stack. fp: the
   entry's __builtin_frame_address(0). The census names a texture's maker
   with them (the first ones are often wrappers shared by all). Records are
   read only inside the mapping that holds fp (the stack). */
static void game_callers(const void *fp, uint64_t *out, uint32_t n)
{
    MemoryInfo mi;
    u32 pi;
    if (!fp || R_FAILED(svcQueryMemory(&mi, &pi, (u64)(uintptr_t)fp))) {
        return;
    }
    const uint64_t end = mi.addr + mi.size;
    const uint64_t *prev = fp, *f = (const uint64_t *)(uintptr_t)prev[0];
    for (uint32_t i = 0; i < n; i++) {
        uintptr_t a = (uintptr_t)f, b = (uintptr_t)prev;
        if (!f || (a & 15) || a <= b || a - b > 0x40000 || a + 16 > end) {
            return;
        }
        out[i] = f[1];
        prev = f;
        f = (const uint64_t *)(uintptr_t)f[0];
    }
}

static bool nvnTextureInitialize(NvnTex *t, const NvnTexBuilder *b)
{
    FIRST("nvnTextureInitialize");
    ensure_device();
    NvnTex rec;
    tex_from_builder(&rec, b);
    /* The game made a texture in this object before (finalized or not, the
       old fields are still there) with the same memory and format, and this
       one is smaller: a scene target lowered in place. Its first size goes
       along, for the scene upscaler (nvn_dk.c scene_stretch). */
    rec.full_w = rec.full_h = 0;
    if ((t->magic == NVN_TEX_MAGIC || t->magic == 0) && t->slot && rec.pool &&
        t->pool == rec.pool && t->off == rec.off && t->format == rec.format &&
        t->target == rec.target && rec.width > 0 && rec.height > 0) {
        uint32_t ow = t->full_w ? t->full_w : (uint32_t)t->width;
        uint32_t oh = t->full_h ? t->full_h : (uint32_t)t->height;
        uint32_t nw = (uint32_t)rec.width, nh = (uint32_t)rec.height;
        if (nw <= ow && nh <= oh && (nw < ow || nh < oh) && ow <= 0xFFFFu && oh <= 0xFFFFu) {
            rec.full_w = (uint16_t)ow;
            rec.full_h = (uint16_t)oh;
        }
    }
    uint32_t pend = 0;
    uint64_t skip = 0; /* bytes of the levels left out (tex_cut) */
    bool live = rec.pool && rec.pool->magic == NVN_POOL_MAGIC;
    bool nocpu = live && (rec.pool->flags & NVN_POOL_CPU_NO_ACCESS);
    /* A pool the CPU may touch: the layout only for a texture tex_cut may
       take (larger than texture_size, with more than one level). */
    bool large = g_tex_size && rec.levels > 1 &&
                 ((uint32_t)rec.width > g_tex_size || (uint32_t)rec.height > g_tex_size);
    if (nocpu || (live && large)) {
        DkImageLayout l;
        if (o2n_nvn_layout(&rec, &l)) {
            rec.cut = (uint8_t)tex_cut(&rec, &l, &skip);
            if (nocpu) {
                pend = nocpu_convert(&rec, skip, dkImageLayoutGetSize(&l));
            }
        }
    }
    uint64_t up[NVN_TEX_CALLERS] = {0};
    game_callers(__builtin_frame_address(0), up, NVN_TEX_CALLERS);
    NvnCall c = {.op = NC_TEX_INIT,
                 .a = {0, 0, 0, (uint64_t)(uintptr_t)__builtin_return_address(0)},
                 .p = {&rec, up}};
    if (rpc(&c) != 0) {
        nocpu_pend_bind(pend, 0);
        o2n_memset(t, 0, sizeof(*t));
        return false;
    }
    rec.magic = NVN_TEX_MAGIC;
    rec.slot = (uint32_t)c.a[0];
    nocpu_pend_bind(pend, rec.slot);
    rec.storage_size = c.a[1];
    rec.gpu = c.a[2];
    o2n_memcpy(t, &rec, sizeof(rec));
    /* Converted first, so the watch keeps the converted bytes as its
       reference. */
    bool watched = asset_tex(&rec);
    if (tiled_add(&rec, watched, skip) && watched) {
        tiled_init(&rec, skip);
    }
    if (asset_tex(&rec)) {
        watch_add(&rec, skip);
    }
    return true;
}

uint32_t g_nvn_top_freed[NVN_TOP_KINDS], g_nvn_top_gen[NVN_TOP_KINDS];
uint64_t g_nvn_top_freed_bytes[NVN_TOP_KINDS];

static void nvnTextureFinalize(NvnTex *t)
{
    if (t->magic == NVN_TEX_MAGIC) {
        tiled_drop(t, false);
        nocpu_pend_tex_gone(t, false);
        NvnCensus *k = nvn_census(t->pool);
        __atomic_fetch_add(&k->tex_freed, 1, __ATOMIC_RELAXED);
        __atomic_fetch_add(&k->tex_freed_bytes, t->storage_size, __ATOMIC_RELAXED);
        NvnTexHost *h = nvn_tex_host(t->slot);
        if (h && h->top_kind && h->top_kind <= NVN_TOP_KINDS &&
            __atomic_load_n(&g_nvn_top_gen[h->top_kind - 1], __ATOMIC_RELAXED) == h->top_gen) {
            __atomic_fetch_add(&g_nvn_top_freed[h->top_kind - 1], 1, __ATOMIC_RELAXED);
            __atomic_fetch_add(&g_nvn_top_freed_bytes[h->top_kind - 1], h->bytes,
                               __ATOMIC_RELAXED);
        }
        /* Queued submits that draw with it may not have run yet, and the
           game may submit commands it recorded before (on the console the
           commands hold the texture's address): the service thread keeps
           the image for them (nvn_dk.c tex_fini). Only with the service
           thread stuck is the slot freed here. */
        NvnCall c = {.op = NC_TEX_FINI, .a = {t->slot}};
        if (h && !post(&c, NULL, 0, 4) && rpc(&c) != 0) {
            h->ok = 0;
            __atomic_store_n(&h->used, 0, __ATOMIC_RELEASE);
        }
    }
    t->magic = 0;
}

static int nvnTextureGetWidth(const NvnTex *t)
{
    return t->width;
}

static int nvnTextureGetHeight(const NvnTex *t)
{
    return t->height;
}

static int nvnTextureGetFormat(const NvnTex *t)
{
    return (int)t->format;
}

static int nvnTextureGetFlags(const NvnTex *t)
{
    return (int)t->flags;
}

static int nvnTextureGetTarget(const NvnTex *t)
{
    return (int)t->target;
}

static int nvnTextureGetStorageSize(const NvnTex *t)
{
    return (int)t->storage_size;
}

/* CPU texel access works on linear textures only (rows at the stride). */
static uint8_t *texel_base(const NvnTex *t, const NvnCopyRegion *r, size_t *row, size_t *bytes)
{
    if (!(t->flags & (NVN_TEX_LINEAR | NVN_TEX_LINEAR_RENDER_TARGET)) || !t->pool || !r ||
        t->stride <= 0) {
        return 0;
    }
    size_t bpp = (size_t)t->stride / (size_t)(t->width > 0 ? t->width : 1);
    if (!bpp) {
        return 0;
    }
    *row = (size_t)t->stride;
    *bytes = (size_t)r->width * bpp;
    return t->pool->mem + t->off + (size_t)r->y * (size_t)t->stride + (size_t)r->x * bpp;
}

/* Texel calls by call site and texture (nvn_priv.h NvnTexelSite): which game
   code reads or writes which texture through WriteTexels / ReadTexels, how
   often and for how long. The frame pacing summary lists them. */
NvnTexelSite g_nvn_texel_sites[NVN_TEXEL_SITES];

/* how: 0 a linear texture copied on the CPU, 1 a block-linear one by a GPU
   copy waited for, 2 a block-linear one read on the CPU (bl_cpu_read). */
static void texel_count(const NvnTex *t, const NvnCopyRegion *r, uint64_t lr, bool read,
                        uint32_t how, uint64_t t0)
{
    uint64_t ns = armTicksToNs(armGetSystemTick() - t0);
    uint32_t slot = t && t->magic == NVN_TEX_MAGIC ? t->slot : 0;
    uint32_t key = (uint32_t)read | how << 1;
    NvnTexelSite *e = NULL;
    /* The site's entry; else a free one is claimed. Two threads that miss
       at once can claim two entries for one site (the log then shows it
       twice). */
    for (uint32_t i = 0; i < NVN_TEXEL_SITES && !e; i++) {
        NvnTexelSite *c = &g_nvn_texel_sites[i];
        if (__atomic_load_n(&c->state, __ATOMIC_ACQUIRE) == 2 && c->lr == lr &&
            c->slot == slot && c->kind == key) {
            e = c;
        }
    }
    for (uint32_t i = 0; i < NVN_TEXEL_SITES && !e; i++) {
        NvnTexelSite *c = &g_nvn_texel_sites[i];
        uint32_t want = 0;
        if (__atomic_compare_exchange_n(&c->state, &want, 1, false, __ATOMIC_ACQ_REL,
                                        __ATOMIC_RELAXED)) {
            c->lr = lr;
            c->slot = slot;
            c->kind = key;
            c->width = t ? (uint32_t)t->width : 0;
            c->height = t ? (uint32_t)t->height : 0;
            c->format = t ? t->format : 0;
            c->calls = c->texels = c->ns = c->calls_all = 0;
            __atomic_store_n(&c->state, 2, __ATOMIC_RELEASE);
            e = c;
        }
    }
    if (!e) {
        __atomic_fetch_add(&g_nvn_texel_sites_full, 1, __ATOMIC_RELAXED);
        return;
    }
    e->rw = r ? (uint32_t)r->width : 0;
    e->rh = r ? (uint32_t)r->height : 0;
    uint64_t b = r && r->width > 0 && r->height > 0 ? (uint64_t)r->width * (uint64_t)r->height : 0;
    __atomic_fetch_add(&e->calls, 1, __ATOMIC_RELAXED);
    __atomic_fetch_add(&e->texels, b, __ATOMIC_RELAXED);
    __atomic_fetch_add(&e->ns, ns, __ATOMIC_RELAXED);
    __atomic_fetch_add(&e->calls_all, 1, __ATOMIC_RELAXED);
}

uint64_t g_nvn_texel_sites_full;

/* nvnTextureReadTexels on a block-linear texture, read on the CPU. The GPU
   copy (NC_TEXELS) stops the game thread and the service thread for a GPU
   round trip (on its own queue; without that queue it also waits for every
   submit queued before it, on a GPU-bound frame tens of ms). NVN
   reads such a texture on the CPU too, and its storage is the game's pool
   memory (the deko3d blocks lie over it), so the CPU can read it the same
   way, as on the console after the game's own sync wait. Taken for level 0
   of a 2D texture of an uncompressed format, and only once a GPU copy of the
   whole texture gave the same bytes as the CPU read with one block height
   and no other (bl_check): a layout this does not know keeps the GPU copy.
   The check proves the addressing. That the game waits for the GPU before
   it reads, as it must on the console, is not checked: a CPU read sees the
   memory as it is at the call, where the GPU copy saw it after all work
   queued before. */
#define BL_CHECK_MAX (64u << 10) /* the largest texture checked, bytes */
#define BL_TRIES 8               /* checks that could not decide, before giving up */
static uint8_t g_bl_buf[BL_CHECK_MAX];
/* The texture's storage as the service thread copied it right after the GPU
   copy (NC_TEXELS a[3], a[4], out[1]): a texture the game draws every frame
   has changed again by the time the game thread compares. g_bl_busy: one
   check at a time; another read meanwhile is not checked. */
static uint8_t g_bl_raw[BL_CHECK_MAX];
static uint32_t g_bl_busy;
static uint32_t g_bl_cpu, g_bl_gpu; /* textures read on the CPU, kept on the GPU copy */

typedef struct {
    NvnTexHost *h;
    const uint8_t *base;
    uint32_t bpb, wb, rows; /* bytes per texel, level 0's width in bytes, rows */
} BlTex;

/* Whether a read can be a CPU read; else *why says why not. */
static bool bl_tex(const NvnTex *t, const NvnView *v, const NvnCopyRegion *r, BlTex *o,
                   const char **why)
{
    *why = "no texture, pool or region";
    if (!t || t->magic != NVN_TEX_MAGIC || !r || !t->pool || t->pool->magic != NVN_POOL_MAGIC ||
        !t->pool->mem || t->off < 0) {
        return false;
    }
    *why = "its pool has no CPU access";
    if (t->pool->flags & NVN_POOL_CPU_NO_ACCESS) {
        return false;
    }
    *why = "its larger levels are left out (texture_size)";
    if (t->cut) {
        return false;
    }
    *why = "not a 2D texture of one sample";
    if ((t->target != NVN_TARGET_2D && t->target != NVN_TARGET_RECTANGLE) || t->samples > 1 ||
        (t->flags & (NVN_TEX_LINEAR | NVN_TEX_LINEAR_RENDER_TARGET))) {
        return false;
    }
    *why = "a level other than 0";
    if (v && (v->set & NVN_VIEW_LEVELS) && v->base_level != 0) {
        return false;
    }
    const O2nNvnFormat *f = o2n_nvn_format(t->format);
    const O2nNvnFormat *vf = v && (v->set & NVN_VIEW_FORMAT) ? o2n_nvn_format(v->format) : f;
    uint32_t bw = 1, bh = 1, vbw = 1, vbh = 1;
    uint32_t b = f && f->image ? o2n_dk_format_block(f->image, &bw, &bh) : 0;
    uint32_t vb = vf && vf->image ? o2n_dk_format_block(vf->image, &vbw, &vbh) : 0;
    *why = "a block-compressed format, or one whose view has other texel sizes";
    if (!b || b != vb || (b & (b - 1)) || b > 16 || bw != 1 || bh != 1 || vbw != 1 || vbh != 1) {
        return false;
    }
    uint32_t w = (uint32_t)(t->width > 0 ? t->width : 1), h = (uint32_t)(t->height > 0 ? t->height : 1);
    *why = "a region outside layer 0 or the texture";
    if (r->x < 0 || r->y < 0 || r->z != 0 || r->width <= 0 || r->height <= 0 || r->depth != 1 ||
        (uint32_t)r->x + (uint32_t)r->width > w || (uint32_t)r->y + (uint32_t)r->height > h) {
        return false;
    }
    NvnTexHost *th = nvn_tex_host(t->slot);
    *why = "no deko3d image";
    if (!th || !th->ok || th->buffer) {
        return false;
    }
    *o = (BlTex){th, t->pool->mem + t->off, b, w * b, h};
    return true;
}

/* Before a CPU read of a CPU-cached pool: lines cached before the GPU wrote. */
static void bl_cache(const NvnTex *t, const BlTex *b, uint32_t tile_h)
{
    if (t->pool->flags & NVN_POOL_CPU_CACHED) {
        uint64_t n = o2n_bl_size(b->wb, b->rows, tile_h);
        dcache_flush((void *)b->base, n < t->storage_size ? n : t->storage_size);
    }
}

/* True when the read was done on the CPU. */
static bool bl_cpu_read(const NvnTex *t, const NvnView *v, const NvnCopyRegion *r, void *out)
{
    BlTex b;
    const char *why;
    if (!bl_tex(t, v, r, &b, &why)) {
        /* Once per texture, for the first 8: which rule kept the GPU copy. */
        static uint32_t logged;
        NvnTexHost *h = t && t->magic == NVN_TEX_MAGIC ? nvn_tex_host(t->slot) : NULL;
        if (h && !h->bl_why && __atomic_fetch_add(&logged, 1, __ATOMIC_RELAXED) < 8) {
            h->bl_why = 1;
            O2N_INFO("NVN: texture %u (%dx%d, format 0x%x, target %u, %d sample(s)): texel reads "
                     "stay GPU copies: %s (region %d,%d,%d %dx%dx%d)",
                     t->slot, t->width, t->height, t->format, t->target, t->samples, why,
                     r ? r->x : 0, r ? r->y : 0, r ? r->z : 0, r ? r->width : 0,
                     r ? r->height : 0, r ? r->depth : 0);
        }
        return false;
    }
    if (__atomic_load_n(&b.h->bl_state, __ATOMIC_ACQUIRE) != 1) {
        return false;
    }
    bl_cache(t, &b, b.h->bl_tile_h);
    o2n_bl_read(b.base, b.wb, b.h->bl_tile_h, (uint32_t)r->x * b.bpb, (uint32_t)r->y,
                (uint32_t)r->width * b.bpb, (uint32_t)r->height, out);
    return true;
}

/* Bytes of the texture's storage the check needs (0: no check): a read of
   the whole of level 0 of a texture not decided yet. */
static uint64_t bl_check_span(const NvnTex *t, const NvnView *v, const NvnCopyRegion *r, BlTex *b)
{
    const char *why;
    if (!bl_tex(t, v, r, b, &why) || __atomic_load_n(&b->h->bl_state, __ATOMIC_ACQUIRE) != 0 ||
        r->x != 0 || r->y != 0 || (uint32_t)r->width * b->bpb != b->wb ||
        (uint32_t)r->height != b->rows || (uint64_t)b->wb * b->rows > BL_CHECK_MAX) {
        return 0;
    }
    return t->storage_size < BL_CHECK_MAX ? t->storage_size : BL_CHECK_MAX;
}

/* After a GPU copy of the whole of level 0 into `got`, with `raw` the
   storage's first `span` bytes as the GPU left them: the block heights (1 to
   32 GOBs) whose CPU read gives the same bytes. Exactly one (or, one GOB
   wide, any: then they all address alike) makes the texture's later reads
   CPU reads. Bytes all alike, several heights or none matching decide
   nothing; after BL_TRIES such checks the texture keeps the GPU copy. */
static void bl_check(const NvnTex *t, const BlTex *bp, const void *got, const uint8_t *raw,
                     uint64_t span)
{
    BlTex b = *bp;
    uint64_t n = (uint64_t)b.wb * b.rows;
    const uint8_t *g = got;
    bool varied = false;
    for (uint64_t i = 1; i < n && !varied; i++) {
        varied = g[i] != g[0];
    }
    uint32_t match = 0, nmatch = 0, best_th = 0;
    uint64_t best = 0; /* the closest height's equal bytes */
    if (varied) {
        for (uint32_t th = 0; th <= 5; th++) {
            if (o2n_bl_size(b.wb, b.rows, th) > span) {
                continue;
            }
            o2n_bl_read(raw, b.wb, th, 0, 0, b.wb, b.rows, g_bl_buf);
            uint64_t eq = 0;
            for (uint64_t i = 0; i < n; i++) {
                eq += g_bl_buf[i] == g[i];
            }
            if (eq > best) {
                best = eq;
                best_th = th;
            }
            if (eq == n) {
                match |= 1u << th;
                nmatch++;
            }
        }
    }
    uint32_t th = match ? (uint32_t)__builtin_ctz(match) : 0;
    bool one_gob = b.wb <= 64;
    uint8_t state = 0;
    if (varied && nmatch && (nmatch == 1 || one_gob)) {
        state = 1;
    } else if (++b.h->bl_tries >= BL_TRIES) {
        state = 2;
    }
    if (!state) {
        return;
    }
    b.h->bl_tile_h = (uint8_t)th;
    __atomic_store_n(&b.h->bl_state, state, __ATOMIC_RELEASE);
    if (state == 1) {
        uint32_t k = __atomic_add_fetch(&g_bl_cpu, 1, __ATOMIC_RELAXED);
        if (k <= 8) {
            /* Which block height the GPU uses for a level 0 smaller than the
               image's blocks is not known (blocklinear.h); this records it. */
            uint32_t asked = nvn_tile_h(t);
            O2N_INFO("NVN: texture %u (%dx%d, format 0x%x): texel reads on the CPU from now on "
                     "(a GPU copy matched blocks of %u GOB(s)%s; asked for the image: %u, or 1 "
                     "with a minimal layout; halved for its height: %u)",
                     t->slot, t->width, t->height, t->format, 1u << th,
                     one_gob ? ", any height: one GOB wide" : "", 1u << asked,
                     1u << o2n_bl_level_tile_h(asked, b.rows));
        }
    } else {
        uint32_t k = __atomic_add_fetch(&g_bl_gpu, 1, __ATOMIC_RELAXED);
        if (k <= 8) {
            O2N_ERR("NVN: texture %u (%dx%d, format 0x%x): texel reads stay GPU copies: %s "
                    "(the closest, blocks of %u GOB(s), gave %lu of %lu bytes; storage %lu bytes)",
                    t->slot, t->width, t->height, t->format,
                    !varied  ? "its bytes were all alike in the last check"
                    : nmatch ? "several block heights matched in the last check"
                             : "no block height gave the GPU copy's bytes in the last check",
                    1u << best_th, (unsigned long)best, (unsigned long)n,
                    (unsigned long)t->storage_size);
        }
    }
}

static void nvnTextureWriteTexels(const NvnTex *t, const NvnView *v, const NvnCopyRegion *r,
                                  const void *src)
{
    const uint64_t t0 = armGetSystemTick(), lr = (uint64_t)(uintptr_t)__builtin_return_address(0);
    tex_gpu_written(t, "nvnTextureWriteTexels");
    size_t row, bytes;
    uint8_t *dst = texel_base(t, r, &row, &bytes);
    if (!dst) {
        /* Block-linear: tiled by a GPU copy on the service thread. */
        FIRST("nvnTextureWriteTexels on a block-linear texture (GPU copy)");
        NvnCall c = {.op = NC_TEXELS, .a = {0, t->magic == NVN_TEX_MAGIC ? t->slot : 0, 0},
                     .p = {v, r, src}};
        rpc(&c);
        texel_count(t, r, lr, false, 1, t0);
        return;
    }
    const uint8_t *s = src;
    for (int y = 0; y < r->height; y++) {
        o2n_memcpy(dst + (size_t)y * row, s + (size_t)y * bytes, bytes);
    }
    texel_count(t, r, lr, false, 0, t0);
}

static void nvnTextureReadTexels(const NvnTex *t, const NvnView *v, const NvnCopyRegion *r,
                                 void *out)
{
    const uint64_t t0 = armGetSystemTick(), lr = (uint64_t)(uintptr_t)__builtin_return_address(0);
    size_t row, bytes;
    uint8_t *src = texel_base(t, r, &row, &bytes);
    if (!src) {
        if (bl_cpu_read(t, v, r, out)) {
            texel_count(t, r, lr, true, 2, t0);
            return;
        }
        FIRST("nvnTextureReadTexels on a block-linear texture (GPU copy)");
        BlTex b;
        uint64_t span = bl_check_span(t, v, r, &b);
        if (span && __atomic_exchange_n(&g_bl_busy, 1, __ATOMIC_ACQUIRE)) {
            span = 0;
        }
        NvnCall c = {.op = NC_TEXELS,
                     .a = {0, t->magic == NVN_TEX_MAGIC ? t->slot : 0, 1,
                           span ? (uint64_t)(uintptr_t)b.base : 0, span},
                     .p = {v, r, NULL},
                     .out = {out, span ? g_bl_raw : NULL}};
        rpc(&c);
        if (span) {
            if (c.result == 0) {
                bl_check(t, &b, out, g_bl_raw, span);
            }
            __atomic_store_n(&g_bl_busy, 0, __ATOMIC_RELEASE);
        }
        texel_count(t, r, lr, true, 1, t0);
        return;
    }
    uint8_t *d = out;
    for (int y = 0; y < r->height; y++) {
        o2n_memcpy(d + (size_t)y * bytes, src + (size_t)y * row, bytes);
    }
    texel_count(t, r, lr, true, 0, t0);
}

static void nvnTextureFlushTexels(const NvnTex *t, const NvnView *v, const NvnCopyRegion *r)
{
    (void)v;
    (void)r;
    cache_flush(t->pool, t->off, (size_t)t->storage_size);
}

static void nvnTextureInvalidateTexels(const NvnTex *t, const NvnView *v, const NvnCopyRegion *r)
{
    (void)v;
    (void)r;
    cache_flush(t->pool, t->off, (size_t)t->storage_size);
}

static void nvnTextureViewSetDefaults(NvnView *v)
{
    o2n_memset(v, 0, sizeof(*v));
}

static void nvnTextureViewSetLevels(NvnView *v, int base, int n)
{
    v->set |= NVN_VIEW_LEVELS;
    v->base_level = (uint8_t)base;
    v->nlevels = (uint8_t)n;
}

static void nvnTextureViewSetLayers(NvnView *v, int min, int n)
{
    v->set |= NVN_VIEW_LAYERS;
    v->min_layer = (uint16_t)min;
    v->nlayers = (uint16_t)n;
}

static void nvnTextureViewSetFormat(NvnView *v, int f)
{
    v->set |= NVN_VIEW_FORMAT;
    v->format = (uint16_t)f;
}

static void nvnTextureViewSetTarget(NvnView *v, int t)
{
    v->set |= NVN_VIEW_TARGET;
    v->target = (uint8_t)t;
}

static void nvnTextureViewSetSwizzle(NvnView *v, int r, int g, int b, int a)
{
    v->set |= NVN_VIEW_SWIZZLE;
    v->swizzle[0] = (uint8_t)r;
    v->swizzle[1] = (uint8_t)g;
    v->swizzle[2] = (uint8_t)b;
    v->swizzle[3] = (uint8_t)a;
}

static void nvnTextureViewSetDepthStencilMode(NvnView *v, int m)
{
    v->set |= NVN_VIEW_DSMODE;
    v->dsmode = (uint8_t)m;
}

/* --- texture and sampler pools ------------------------------------------------------- */

static uint8_t *desc_slot(const NvnDescPool *dp, int id);

/* The driver-reserved descriptors get the placeholders. */
static void fill_reserved(NvnDescPool *dp, const void *desc)
{
    if (!g_nvn_dummy_ok) {
        return;
    }
    int n = dp->n < NVN_RESERVED_DESCRIPTORS ? dp->n : NVN_RESERVED_DESCRIPTORS;
    for (int i = 0; i < n; i++) {
        uint8_t *d = desc_slot(dp, i);
        if (d) {
            o2n_memcpy(d, desc, 32);
        }
    }
    cache_flush(dp->pool, dp->off, (size_t)n * 32);
}

/* The texture pools in use (a game has one or two), for tex_skip. */
static NvnDescPool *g_tex_pools[8];

static bool nvnTexturePoolInitialize(NvnDescPool *tp, const NvnPool *p, int64_t off, int n)
{
    FIRST("nvnTexturePoolInitialize");
    ensure_device();
    tp->pool = p;
    tp->off = off;
    tp->n = n;
    tp->magic = NVN_DPOOL_MAGIC;
    fill_reserved(tp, &g_nvn_dummy_tex);
    for (uint32_t i = 0; i < 8; i++) {
        NvnDescPool *none = NULL;
        if (__atomic_load_n(&g_tex_pools[i], __ATOMIC_ACQUIRE) == tp ||
            __atomic_compare_exchange_n(&g_tex_pools[i], &none, tp, false, __ATOMIC_ACQ_REL,
                                        __ATOMIC_ACQUIRE)) {
            break;
        }
    }
    return true;
}

static void nvnTexturePoolFinalize(NvnDescPool *tp)
{
    for (uint32_t i = 0; i < 8; i++) {
        NvnDescPool *own = tp;
        __atomic_compare_exchange_n(&g_tex_pools[i], &own, NULL, false, __ATOMIC_ACQ_REL,
                                    __ATOMIC_ACQUIRE);
    }
    tp->magic = 0;
}

static const NvnPool *nvnTexturePoolGetMemoryPool(const NvnDescPool *tp)
{
    return tp->pool;
}

static int64_t nvnTexturePoolGetMemoryOffset(const NvnDescPool *tp)
{
    return tp->off;
}

static int nvnTexturePoolGetSize(const NvnDescPool *tp)
{
    return tp->n;
}

static uint8_t *desc_slot(const NvnDescPool *dp, int id)
{
    if (!dp || !dp->pool || id < 0 || id >= dp->n) {
        return 0;
    }
    uint64_t off = (uint64_t)dp->off + (uint64_t)id * 32u;
    if (off + 32 > dp->pool->size) {
        return 0;
    }
    return dp->pool->mem + off;
}

NvnRegEntry g_nvn_reg_tex[NVN_REG_TEX_PAGES * NVN_REG_PAGE];
NvnRegEntry g_nvn_reg_img[NVN_REG_IMG_PAGES * NVN_REG_PAGE];
uint16_t g_nvn_reg_tex_dir[NVN_REG_IDS >> NVN_REG_PAGE_BITS];
uint16_t g_nvn_reg_img_dir[NVN_REG_IDS >> NVN_REG_PAGE_BITS];
static uint32_t g_reg_tex_pages, g_reg_img_pages;

/* The table entry of a texture or image id (nvn_priv.h), its range's page
   taken on the first registration in it; NULL when the pages ran out. */
static NvnRegEntry *reg_entry(bool image, uint32_t id)
{
    if (id >= NVN_REG_IDS) {
        return NULL;
    }
    uint16_t *d = &(image ? g_nvn_reg_img_dir : g_nvn_reg_tex_dir)[id >> NVN_REG_PAGE_BITS];
    uint32_t pg = __atomic_load_n(d, __ATOMIC_ACQUIRE);
    if (!pg) {
        uint32_t *used = image ? &g_reg_img_pages : &g_reg_tex_pages;
        uint32_t pages = image ? NVN_REG_IMG_PAGES : NVN_REG_TEX_PAGES;
        uint32_t n = __atomic_load_n(used, __ATOMIC_RELAXED) < pages
                         ? __atomic_fetch_add(used, 1, __ATOMIC_RELAXED)
                         : pages;
        if (n >= pages) {
            ONCE("NVN: the %s registration table is full (%u ranges of %u ids); "
                 "registrations at id %u and other new ranges are not named in diagnostics",
                 image ? "image" : "texture", pages, NVN_REG_PAGE, id);
            return NULL;
        }
        uint16_t z = 0;
        pg = n + 1;
        if (!__atomic_compare_exchange_n(d, &z, (uint16_t)pg, false, __ATOMIC_ACQ_REL,
                                         __ATOMIC_ACQUIRE)) {
            pg = z; /* another thread took a page for the range first: that one */
        }
    }
    return &(image ? g_nvn_reg_img : g_nvn_reg_tex)[(pg - 1) * NVN_REG_PAGE +
                                                    (id & (NVN_REG_PAGE - 1))];
}

/* A registered view that deko3d would make reach past its texture's
   image (its release build checks nothing of a view; nvn_dk.c view_fits
   does so for targets and copies). For an array image the descriptor
   starts layer-offset layers in and spans the layers asked for, or the
   image's less the offset: an offset at or past the last layer starts past
   the image and wraps the count to thousands, a count past the last layer
   lets the shader's layer index read past it. A level past the image's
   asks for levels it does not have. The GPU then reads past the image
   (a texture unit page fault). The view is kept inside: the last layer or
   level at most, the count cut. Logged (the first 16). */
static void view_keep_inside(uint32_t slot, const NvnView *v, DkImageView *view)
{
    const NvnTexHost *h = nvn_tex_host(slot);
    if (!v || !h || !h->ok) {
        return;
    }
    uint32_t off = view->layerOffset, cnt = view->layerCount, lvl = view->mipLevelOffset;
    bool cut = false;
    bool array = h->target == NVN_TARGET_1D_ARRAY || h->target == NVN_TARGET_2D_ARRAY ||
                 h->target == NVN_TARGET_2D_MULTISAMPLE_ARRAY ||
                 h->target == NVN_TARGET_CUBEMAP_ARRAY;
    if (array && (v->set & NVN_VIEW_LAYERS) && h->layers) {
        if (off >= h->layers) {
            view->layerOffset = (uint16_t)(h->layers - 1);
            view->layerCount = 1;
            cut = true;
        } else if (cnt && off + cnt > h->layers) {
            view->layerCount = (uint16_t)(h->layers - off);
            cut = true;
        }
    }
    if ((v->set & NVN_VIEW_LEVELS) && h->levels && lvl >= h->levels) {
        view->mipLevelOffset = (uint8_t)(h->levels - 1);
        view->mipLevelCount = 1;
        cut = true;
    }
    static uint32_t told;
    if (cut && __atomic_fetch_add(&told, 1, __ATOMIC_RELAXED) < 16) {
        O2N_ERR("NVN: texture %u (%ux%u format 0x%x, target %u, pool %u, %u layers, %u levels) "
                "registered with a view of layers %u+%u, levels from %u: deko3d would read past "
                "its image; kept inside it",
                slot, h->width, h->height, h->format, h->target, h->pool, h->layers, h->levels, off,
                cnt, lvl);
    }
}

/* The descriptor of a texture's view (o2n_nvn_view's). It starts below
   the first s levels, which got no data (tex_skip). */
static void desc_make(const NvnTex *t, const NvnView *v, DkImageView *view, bool image,
                      uint32_t s, DkImageDescriptor *d)
{
    const NvnTexHost *h = nvn_tex_host(t->slot);
    view_keep_inside(t->slot, v, view);
    if (s && h && s < h->levels && view->mipLevelOffset < s) {
        uint32_t end = view->mipLevelOffset + view->mipLevelCount;
        view->mipLevelCount = (uint8_t)(!view->mipLevelCount ? 0 : end > s ? end - s : 1);
        view->mipLevelOffset = (uint8_t)s;
    }
    dkImageDescriptorInitialize(d, view, image, false);
    if (view->format) {
        /* A view in a format of another block size (BC7 written as
           RGBA32_Uint blocks): deko3d keeps the image's texel size
           (o2n_nvn_tic_view_dims). */
        const O2nNvnFormat *f = o2n_nvn_format(t->format);
        uint32_t w[8];
        o2n_memcpy(w, d, sizeof(w));
        if (f && o2n_nvn_tic_view_dims(w, f->image, (uint32_t)view->format)) {
            o2n_memcpy(d, w, sizeof(w));
            ONCE("NVN: texture %u (format 0x%x) registered as %s in format 0x%x of another block "
                 "size; its size is given in the view's texels",
                 t->slot, t->format, image ? "an image" : "a texture",
                 v && (v->set & NVN_VIEW_FORMAT) ? v->format : 0);
        }
    }
}

/* The game's texture registrations (register_tex) and tex_skip's check of
   what a descriptor slot holds with its rewrite: without it, a texture
   registered at the id between the two would get the old texture's
   descriptor. */
static O2nSpin g_desc_lock = O2N_SPIN_INIT;

/* A texture whose first n levels get no data (t2t_put): it is drawn from
   level n on, as one loaded with fewer levels. Descriptors made from now
   on start there (desc_make); the ones the game registered before are
   written again, each where a pool still holds this texture's at the id
   the table names (the table is by id, whatever the pool). */
static void tex_skip(const NvnTex *t, uint32_t n)
{
    NvnTexHost *h = nvn_tex_host(t->slot);
    n = n > t->cut ? n - t->cut : 0; /* levels texture_size left out hold none anyway */
    uint32_t was = h ? __atomic_load_n(&h->skip, __ATOMIC_ACQUIRE) : 0;
    if (!h || n <= was) {
        return;
    }
    __atomic_store_n(&h->skip, (uint8_t)n, __ATOMIC_RELEASE);
    static uint32_t told;
    if (__atomic_fetch_add(&told, 1, __ATOMIC_RELAXED) < 4) {
        O2N_INFO("NVN: texture %u (%dx%d format 0x%x, %d levels) is filled from smaller "
                 "block-compressed textures, level for level; each level is put where it "
                 "fits and the texture is drawn from level %u on",
                 t->slot, t->width, t->height, t->format, t->levels, n);
    }
    for (uint32_t i = 0; i < 8; i++) {
        const NvnDescPool *tp = __atomic_load_n(&g_tex_pools[i], __ATOMIC_ACQUIRE);
        for (int id = 0; tp && tp->magic == NVN_DPOOL_MAGIC && id < tp->n; id++) {
            uint32_t pg = (uint32_t)id < NVN_REG_IDS
                              ? __atomic_load_n(&g_nvn_reg_tex_dir[id >> NVN_REG_PAGE_BITS],
                                                __ATOMIC_ACQUIRE)
                              : 0;
            if (!pg) {
                id |= (int)(NVN_REG_PAGE - 1); /* a range with no registration */
                continue;
            }
            const NvnRegEntry *e =
                &g_nvn_reg_tex[(pg - 1) * NVN_REG_PAGE + ((uint32_t)id & (NVN_REG_PAGE - 1))];
            uint8_t *dst = desc_slot(tp, id);
            DkImageView view;
            DkImageDescriptor d;
            if (!dst || __atomic_load_n(&e->slot, __ATOMIC_ACQUIRE) != t->slot) {
                continue;
            }
            o2n_spin_lock(&g_desc_lock);
            bool put = __atomic_load_n(&e->slot, __ATOMIC_ACQUIRE) == t->slot &&
                       o2n_nvn_view(t->slot, &e->view, &view);
            if (put) {
                desc_make(t, &e->view, &view, false, was, &d);
                put = o2n_memcmp(dst, &d, sizeof(d)) == 0 &&
                      o2n_nvn_view(t->slot, &e->view, &view);
            }
            if (put) {
                desc_make(t, &e->view, &view, false, n, &d);
                o2n_memcpy(dst, &d, sizeof(d));
            }
            o2n_spin_unlock(&g_desc_lock);
            if (put) {
                cache_flush(tp->pool, tp->off + (int64_t)id * 32, 32);
            }
        }
    }
}

static void register_tex(const NvnDescPool *tp, int id, const NvnTex *t, const NvnView *v,
                         bool image)
{
    uint8_t *dst = desc_slot(tp, id);
    if (!dst || !t || t->magic != NVN_TEX_MAGIC) {
        ONCE("NVN: texture registration %d outside its pool, or of an uninitialized texture",
             id);
        return;
    }
    DkImageView view;
    if (!o2n_nvn_view(t->slot, v, &view)) {
        ONCE("NVN: texture %u has no image (format 0x%x); it is registered as a 1x1 white "
             "placeholder",
             t->slot, t->format);
        NvnRegEntry *e = reg_entry(image, (uint32_t)id);
        o2n_spin_lock(&g_desc_lock);
        if (g_nvn_dummy_ok) {
            o2n_memcpy(dst, &g_nvn_dummy_tex, 32);
        }
        if (e) {
            __atomic_store_n(&e->slot, 0, __ATOMIC_RELEASE); /* no longer the id's old texture */
        }
        o2n_spin_unlock(&g_desc_lock);
        if (g_nvn_dummy_ok) {
            cache_flush(tp->pool, tp->off + (int64_t)id * 32, 32);
        }
        return;
    }
    DkImageDescriptor d;
    const NvnTexHost *h = nvn_tex_host(t->slot);
    NvnRegEntry *e = reg_entry(image, (uint32_t)id);
    o2n_spin_lock(&g_desc_lock);
    desc_make(t, v, &view, image, h && !image ? __atomic_load_n(&h->skip, __ATOMIC_ACQUIRE) : 0,
              &d);
    o2n_memcpy(dst, &d, sizeof(d));
    if (e) {
        if (v) {
            o2n_memcpy(&e->view, v, sizeof(e->view));
        } else {
            o2n_memset(&e->view, 0, sizeof(e->view));
        }
        __atomic_store_n(&e->slot, t->slot, __ATOMIC_RELEASE);
    }
    o2n_spin_unlock(&g_desc_lock);
    cache_flush(tp->pool, tp->off + (int64_t)id * 32, 32);
    if (t->has_layout) {
        watch_registered(t->slot);
    }
}

static void nvnTexturePoolRegisterTexture(const NvnDescPool *tp, int id, const NvnTex *t,
                                          const NvnView *v)
{
    FIRST("nvnTexturePoolRegisterTexture");
    register_tex(tp, id, t, v, false);
}

volatile uint32_t g_nvn_first_image;

static void nvnTexturePoolRegisterImage(const NvnDescPool *tp, int id, const NvnTex *t,
                                        const NvnView *v)
{
    FIRST("nvnTexturePoolRegisterImage");
    if (!g_nvn_first_image) {
        __atomic_store_n(&g_nvn_first_image, 1, __ATOMIC_RELEASE);
        o2n_nvn_rx_first_image();
    }
    register_tex(tp, id, t, v, true);
}

static bool nvnSamplerPoolInitialize(NvnDescPool *sp, const NvnPool *p, int64_t off, int n)
{
    FIRST("nvnSamplerPoolInitialize");
    ensure_device();
    sp->pool = p;
    sp->off = off;
    sp->n = n;
    sp->magic = NVN_DPOOL_MAGIC;
    fill_reserved(sp, &g_nvn_dummy_samp);
    return true;
}

static void register_params(const NvnDescPool *sp, int id, const NvnSamplerParams *pp)
{
    uint8_t *dst = desc_slot(sp, id);
    if (!dst) {
        ONCE("NVN: sampler registration %d outside its pool", id);
        return;
    }
    DkSamplerDescriptor d;
    NvnCall c = {.op = NC_SAMPLER_DESC, .p = {pp}, .out = {&d}};
    if (rpc(&c) != 0) {
        return;
    }
    o2n_memcpy(dst, &d, sizeof(d));
    cache_flush(sp->pool, sp->off + (int64_t)id * 32, 32);
}

static void nvnSamplerPoolRegisterSampler(const NvnDescPool *sp, int id, const NvnSampler *s)
{
    FIRST("nvnSamplerPoolRegisterSampler");
    register_params(sp, id, &s->p);
}

static void nvnSamplerPoolRegisterSamplerBuilder(const NvnDescPool *sp, int id,
                                                 const NvnSamplerBuilder *b)
{
    FIRST("nvnSamplerPoolRegisterSamplerBuilder");
    register_params(sp, id, &b->p);
}

/* --- samplers ------------------------------------------------------------------------- */

static void nvnSamplerBuilderSetDevice(NvnSamplerBuilder *b, void *d)
{
    b->dev = d;
}

static void nvnSamplerBuilderSetMinMagFilter(NvnSamplerBuilder *b, int mi, int ma)
{
    b->p.min_filter = (uint8_t)mi;
    b->p.mag_filter = (uint8_t)ma;
}

static void nvnSamplerBuilderSetWrapMode(NvnSamplerBuilder *b, int s, int t, int r)
{
    b->p.wrap_s = (uint8_t)s;
    b->p.wrap_t = (uint8_t)t;
    b->p.wrap_r = (uint8_t)r;
}

static void nvnSamplerBuilderSetLodClamp(NvnSamplerBuilder *b, float lo, float hi)
{
    b->p.lod_min = lo;
    b->p.lod_max = hi;
}

static void nvnSamplerBuilderSetLodBias(NvnSamplerBuilder *b, float v)
{
    b->p.lod_bias = v;
}

static void nvnSamplerBuilderSetCompare(NvnSamplerBuilder *b, int m, int f)
{
    b->p.compare_mode = (uint8_t)m;
    b->p.compare_func = (uint8_t)f;
}

static void nvnSamplerBuilderSetBorderColor(NvnSamplerBuilder *b, const float *c)
{
    for (int i = 0; i < 4; i++) {
        b->p.border[i] = c[i];
    }
}

static void nvnSamplerBuilderSetMaxAnisotropy(NvnSamplerBuilder *b, float v)
{
    b->p.aniso = v;
}

static void nvnSamplerBuilderSetReductionFilter(NvnSamplerBuilder *b, int r)
{
    b->p.reduction = (uint8_t)r;
}

static bool nvnSamplerInitialize(NvnSampler *s, const NvnSamplerBuilder *b)
{
    FIRST("nvnSamplerInitialize");
    s->magic = NVN_SAMPLER_MAGIC;
    s->zero = 0;
    o2n_memcpy(&s->p, &b->p, sizeof(s->p));
    return true;
}

static void nvnSamplerFinalize(NvnSampler *s)
{
    s->magic = 0;
}

/* --- programs ---------------------------------------------------------------------------- */

static bool nvnProgramInitialize(NvnProg *p, void *d)
{
    (void)d;
    FIRST("nvnProgramInitialize");
    o2n_memset(p, 0, sizeof(*p));
    p->magic = NVN_PROG_MAGIC;
    return true;
}

static uint32_t take_prog_slot(void)
{
    o2n_spin_lock(&g_nvn.lock);
    for (uint32_t b = 0; b < NVN_PROG_BLOCKS; b++) {
        NvnProgHost *blk = g_nvn.prog[b];
        if (!blk) {
            o2n_spin_unlock(&g_nvn.lock);
            /* A new block of the table: made on the service thread. */
            NvnCall c = {.op = NC_PROG_BLOCK, .a = {b}};
            rpc(&c);
            o2n_spin_lock(&g_nvn.lock);
            blk = g_nvn.prog[b];
            if (!blk) {
                break;
            }
        }
        for (uint32_t i = 0; i < NVN_PROG_BLOCK; i++) {
            if (!blk[i].used) {
                o2n_memset(&blk[i], 0, sizeof(blk[i]));
                blk[i].used = 1;
                o2n_spin_unlock(&g_nvn.lock);
                return b * NVN_PROG_BLOCK + i + 1;
            }
        }
    }
    o2n_spin_unlock(&g_nvn.lock);
    return 0;
}

/* Shader keys by where the code was and its control header. The code of a
   keyed shader may be given back (NC_SHADER_SEEN: the runtime runs its own
   translated shaders), so setting the same shader again must take the key
   from here instead of hashing what is there now. Only shaders that made it
   into this table are reported as seen. */
#define SHADER_CACHE_BITS 16
#define SHADER_CACHE_PROBES 32
typedef struct {
    uint64_t data, head, key;
    uint64_t cpu;  /* the code's CPU address if it may be given back, else 0 */
    uint64_t same; /* head's hash without the variant ID (shader_key) */
    uint32_t ncode, used;
} ShaderCacheEnt;
static ShaderCacheEnt g_shader_cache[1u << SHADER_CACHE_BITS];
static O2nSpin g_shader_cache_lock = O2N_SPIN_INIT;
static uint32_t g_shader_cache_used, g_shader_cache_full;

void o2n_nvn_shader_cache_stats(uint32_t *used, uint32_t *full)
{
    *used = __atomic_load_n(&g_shader_cache_used, __ATOMIC_RELAXED);
    *full = __atomic_load_n(&g_shader_cache_full, __ATOMIC_RELAXED);
}

static uint64_t fnv1a(const uint8_t *p, size_t n)
{
    uint64_t h = 0xcbf29ce484222325ull;
    for (size_t i = 0; i < n; i++) {
        h = (h ^ p[i]) * 0x100000001b3ull;
    }
    return h;
}

/* Looks (data, ncode, head) up; inserts key (and cpu, same) if insert and it
   is missing. True if found (*key set) or inserted. insert 2: a shader keyed
   ahead (code_pool_prekey), an entry left as it is if there; such an entry
   is marked until a lookup finds it, which sets *pre (pre may be NULL). */
static bool shader_cache(uint64_t data, uint32_t ncode, uint64_t head, uint64_t *key, int insert,
                         uint64_t cpu, uint64_t same, bool *pre)
{
    uint64_t h = (data ^ head ^ ncode) * 0x9e3779b97f4a7c15ull;
    uint32_t mask = (1u << SHADER_CACHE_BITS) - 1, i = (uint32_t)(h >> 40) & mask;
    bool done = false;
    o2n_spin_lock(&g_shader_cache_lock);
    for (uint32_t n = 0; n < SHADER_CACHE_PROBES && !done; n++, i = (i + 1) & mask) {
        ShaderCacheEnt *e = &g_shader_cache[i];
        if (e->used && e->data == data && e->ncode == ncode && e->head == head) {
            if (insert == 2) {
                *key = e->key;
            } else if (insert) {
                e->used = 1;
                e->key = *key;
                e->cpu = cpu;
                e->same = same;
            } else {
                *key = e->key;
                if (pre && e->used == 2) {
                    e->used = 1;
                    *pre = true;
                }
            }
            done = true;
        } else if (!e->used) {
            if (insert) {
                e->data = data;
                e->ncode = ncode;
                e->head = head;
                e->key = *key;
                e->cpu = cpu;
                e->same = same;
                e->used = insert == 2 ? 2 : 1;
                g_shader_cache_used++;
                done = true;
            }
            break;
        }
    }
    if (insert && !done) {
        g_shader_cache_full++;
    }
    o2n_spin_unlock(&g_shader_cache_lock);
    return done;
}

/* The key of code given back at cpu (an entry that kept its CPU address): a
   pool made again over the same memory names it by a new GPU address, and an
   archive's variants of one shader share its code, their control sections
   differing only in bytes 0x20..0x2f (an ID). Nothing wrote the code since, so
   it is that entry's code: same compares the control without the ID. Scans the
   table, which happens only then. */
static bool shader_cache_by_cpu(uint64_t cpu, uint32_t ncode, uint64_t same, uint64_t *key)
{
    bool found = false;
    o2n_spin_lock(&g_shader_cache_lock);
    for (uint32_t i = 0; i < (1u << SHADER_CACHE_BITS) && !found; i++) {
        const ShaderCacheEnt *e = &g_shader_cache[i];
        if (e->used && e->cpu == cpu && e->ncode == ncode && e->same == same) {
            *key = e->key;
            found = true;
        }
    }
    o2n_spin_unlock(&g_shader_cache_lock);
    return found;
}

/* The first 8 bytes of SHA-256 over head (0x48 bytes) and code. */
static uint64_t key_of(const uint8_t *head, const uint8_t *code, uint32_t ncode)
{
    O2nSha256 h;
    o2n_sha256_init(&h);
    o2n_sha256_update(&h, head, 0x48);
    o2n_sha256_update(&h, code, ncode);
    uint8_t md[32];
    o2n_sha256_final(&h, md);
    uint64_t k = 0;
    for (int i = 0; i < 8; i++) {
        k = k << 8 | md[i];
    }
    return k;
}

/* The key cache's two hashes of a control section: of its first 0x48 bytes
   (0x30..0x33 as zero, *head the bytes hashed) and of them without the
   variant ID (0x20..0x2f). */
static void ctl_hashes(const uint8_t *ctl, uint8_t head[0x48], uint64_t *hh, uint64_t *same)
{
    uint8_t idless[0x48];
    o2n_memcpy(head, ctl, 0x48);
    o2n_memset(head + 0x30, 0, 4);
    o2n_memcpy(idless, head, sizeof(idless));
    o2n_memset(idless + 0x20, 0, 0x10);
    *hh = fnv1a(head, 0x48);
    *same = fnv1a(idless, sizeof(idless));
}

static uint64_t rd64(const uint8_t *p)
{
    uint64_t v;
    o2n_memcpy(&v, p, 8);
    return v;
}

static uint32_t rd32(const uint8_t *p)
{
    uint32_t v;
    o2n_memcpy(&v, p, 4);
    return v;
}

/* Shader code is given back where keyed code fills a chunk of its pool
   (NC_SHADER_SEEN), but most shaders in a game's files are never set, so most
   code would stay. A code pool may be one BNSH file's code section (section 4
   of its relocation table, the pool's exact size). So at the first shader
   keyed in a pool, its file is looked for before that shader's control
   section: the nearest BNSH header on a mapped, readable 4 KiB page (files
   load 4 KiB aligned). If one of its stage records names that control section,
   every other shader of the file whose code lies in the pool is keyed now and
   handed to the service thread (its constants kept, its code given back).
   Anything else changes nothing. */
#define PREKEY_BACK (16ull << 20)
static uint32_t g_prekey_pools, g_prekey_missed;

/* A pointer field of a BNSH file as an offset into it: stored as one, an
   address once the game relocated the file (nn::util: every field read here
   is in the file's relocation table). ~0 if it points elsewhere. */
static uint64_t bn_off(uint64_t fa, uint64_t fsz, uint64_t v)
{
    return v < fsz ? v : v - fa < fsz ? v - fa : ~0ull;
}

static bool bn_in(uint64_t off, uint64_t n, uint64_t fsz)
{
    return off <= fsz && n <= fsz - off;
}

/* Whether [a, a + n) can be read: readable now (svcQueryMemory), or lazy
   memory not mapped yet (a read maps it). A chunk counted as mapped may
   still not be readable: another pool's memory the CPU may not touch. */
static bool prekey_readable(const O2nCommit *c, uint64_t a, uint64_t n)
{
    uint64_t ch = 1ull << c->shift;
    for (uint64_t p = a & ~0xfffull; p < a + n;) {
        MemoryInfo mi;
        u32 pi;
        if (!o2n_commit_inside(c, p) || R_FAILED(svcQueryMemory(&mi, &pi, p)) ||
            mi.addr + mi.size <= p) {
            return false;
        }
        uint64_t next = mi.addr + mi.size;
        for (uint64_t q = p; !(mi.perm & Perm_R) && q < next && q < a + n;
             q = (q & ~(ch - 1)) + ch) {
            if (o2n_commit_mapped(c, q)) {
                return false;
            }
        }
        p = next;
    }
    return true;
}

/* The BNSH file holding the control section at ctl: its start and size,
   NULL if none (see above). *hdr: the header found, valid or not. */
static const uint8_t *prekey_file(const O2nCommit *c, uint64_t ctl, uint64_t *fsz,
                                  uint64_t *hdr)
{
    uint64_t rlo = 0, rhi = 0;
    bool rok = false;
    for (uint64_t b = ctl & ~0xfffull; ctl - b <= PREKEY_BACK && o2n_commit_inside(c, b);
         b -= 0x1000) {
        const uint8_t *p = (const uint8_t *)(uintptr_t)b;
        if (!o2n_commit_mapped(c, b)) {
            continue;
        }
        if (b < rlo || b >= rhi) {
            MemoryInfo mi;
            u32 pi;
            if (R_FAILED(svcQueryMemory(&mi, &pi, b))) {
                return NULL;
            }
            rlo = mi.addr;
            rhi = mi.addr + mi.size;
            rok = mi.perm & Perm_R;
        }
        if (rok && !memcmp(p, "BNSH\0\0\0\0", 8) && !memcmp(p + 0x60, "grsc", 4)) {
            *hdr = b;
            *fsz = rd32(p + 0x1c);
            return *fsz > ctl + 0x48 - b && *fsz < (1ull << 31) && prekey_readable(c, b, *fsz)
                       ? p
                       : NULL;
        }
    }
    return NULL;
}

static void code_pool_prekey(uint64_t cpu, const uint8_t *ctl)
{
    NvnPoolHost *h = NULL;
    uint32_t slot = 0;
    for (uint32_t i = 0, ptop = nvn_pools_top(); i < ptop && !h; i++) {
        NvnPoolHost *p = &g_nvn.pools[i];
        uint64_t lo = (uint64_t)(uintptr_t)p->cpu;
        if (p->used && lo && (p->flags & NVN_POOL_SHADER_CODE) &&
            __atomic_load_n(&p->state, __ATOMIC_ACQUIRE) == 1 && cpu - lo < p->size) {
            h = p;
            slot = i + 1;
        }
    }
    if (!h || __atomic_exchange_n(&h->prekeyed, 1, __ATOMIC_ACQ_REL)) {
        return;
    }
    const O2nCommit *c = &g_o2n_commit;
    uint64_t cta = (uint64_t)(uintptr_t)ctl, hdr = 0;
    uint64_t lo = (uint64_t)(uintptr_t)h->cpu, fsz = 0;
    const uint8_t *f = prekey_file(c, cta, &fsz, &hdr);
    uint64_t fa = (uint64_t)(uintptr_t)f;
    uint32_t nvar = f ? rd32(f + 0x7c) : 0;
    uint64_t pvar = f ? bn_off(fa, fsz, rd64(f + 0x80)) : 0;
    const char *why = !hdr  ? "no BNSH header before its first shader's control section"
                      : !f ? "the BNSH header before its first shader's control section does "
                             "not cover it"
                           : NULL;
    if (f && (nvar > (1u << 20) || !bn_in(pvar, 0x40ull * nvar, fsz))) {
        why = "its BNSH file's variation table is not valid";
        f = NULL;
    }
    /* Two passes: the stage record of this shader (nothing is given back
       without it), then the keys, handed over in batches (no heap on game
       threads). A code pointer in the pool is the code (the file's code
       section placed there, in place or not); one into the file is a copy,
       found in the pool where this shader's code lies (delta) and keyed only
       where the pool holds the same bytes. */
    NvnPrekey v[64];
    uint32_t n = 0, keyed = 0, skipped = 0, recs = 0;
    uint64_t gave = 0, delta = 0;
    bool mine = false;
    for (int pass = 0; f && pass < 2 && (pass == 0 || mine); pass++) {
        for (uint32_t i = 0; i < nvar; i++) {
            uint64_t prog = bn_off(fa, fsz, rd64(f + pvar + 0x40ull * i + 0x10));
            for (uint32_t st = 0; prog && bn_in(prog, 0x38, fsz) && st < 6; st++) {
                uint64_t sc = bn_off(fa, fsz, rd64(f + prog + 8 + 8 * st));
                if (!sc || !bn_in(sc, 0x20, fsz)) {
                    continue;
                }
                uint64_t pctl = bn_off(fa, fsz, rd64(f + sc + 8)), raw = rd64(f + sc + 0x10);
                uint64_t co = bn_off(fa, fsz, raw);
                uint64_t ca = raw - lo < h->size ? raw : co != ~0ull ? fa + co : 0;
                uint32_t ncode = rd32(f + sc + 0x18);
                bool in_file = ca && bn_in(ca - fa, ncode, fsz);
                const uint8_t *sctl = f + pctl;
                if (!bn_in(pctl, 0x48, fsz) || !ncode || !ca ||
                    !(in_file || bn_in(ca - lo, ncode, h->size)) ||
                    rd32(sctl) != 0x98761234u || rd32(sctl + 4) != 0xc9 ||
                    rd32(sctl + 0x44) != ncode) {
                    skipped += pass;
                    continue;
                }
                if (pass == 0) {
                    recs++;
                    if (sctl == ctl && !mine) {
                        mine = true;
                        delta = cpu - ca;
                    }
                    continue;
                }
                uint64_t scpu = ca + delta;
                const uint8_t *code = (const uint8_t *)(uintptr_t)scpu;
                if (!bn_in(scpu - lo, ncode, h->size) || (delta && !in_file)) {
                    skipped++;
                    continue;
                }
                uint8_t head[0x48];
                uint64_t hh, same, k, data = h->gpu + (scpu - lo);
                ctl_hashes(sctl, head, &hh, &same);
                if (shader_cache(data, ncode, hh, &k, 0, 0, 0, NULL)) {
                    continue; /* keyed already (by the game, or another stage record) */
                }
                if (o2n_nvn_code_gone(scpu, ncode)) {
                    /* A variant of a shader keyed and given back (shader_key). */
                    if (!shader_cache_by_cpu(scpu, ncode, same, &k)) {
                        skipped++;
                        continue;
                    }
                } else if (delta && o2n_memcmp(code, (const void *)(uintptr_t)ca, ncode)) {
                    skipped++; /* not the file's code: left alone */
                    continue;
                } else {
                    k = key_of(head, code, ncode);
                }
                if (!shader_cache(data, ncode, hh, &k, 2, scpu, same, NULL)) {
                    skipped++; /* the table is full: its code stays */
                    continue;
                }
                uint32_t c1a = rd32(sctl + 0x40);
                v[n++] = (NvnPrekey){scpu, ncode, c1a < ncode ? c1a : ncode, k};
                keyed++;
                if (n == sizeof(v) / sizeof(v[0])) {
                    NvnCall call = {.op = NC_SHADER_POOL, .a = {n, slot}, .p = {v}};
                    rpc(&call);
                    gave += call.a[2];
                    n = 0;
                }
            }
        }
    }
    if (n) {
        NvnCall call = {.op = NC_SHADER_POOL, .a = {n, slot}, .p = {v}};
        rpc(&call);
        gave += call.a[2];
    }
    uint32_t told = mine ? __atomic_fetch_add(&g_prekey_pools, 1, __ATOMIC_RELAXED)
                         : __atomic_fetch_add(&g_prekey_missed, 1, __ATOMIC_RELAXED);
    if (told < 8 || (told & (told - 1)) == 0) {
        if (mine) {
            O2N_INFO("NVN: shader code pool %u (%lu KiB): %u shaders of its BNSH file (%s) "
                     "keyed ahead (%u not), %lu KiB of code given back (%u pools so far)",
                     slot, (unsigned long)(h->size >> 10), keyed,
                     delta ? "a copy of its code" : "its code section", skipped,
                     (unsigned long)(gave >> 10), told + 1);
        } else {
            /* Where things were, for the next try: the control section,
               the header and the pool. */
            O2N_INFO("NVN: shader code pool %u (%lu KiB at 0x%lx): %s (control section at "
                     "0x%lx, %s lazy memory; header at 0x%lx; %u stage records; %u pools so "
                     "far); its code is given back only as shaders are set",
                     slot, (unsigned long)(h->size >> 10), (unsigned long)lo,
                     why ? why : "no stage record of its BNSH file names its first shader",
                     (unsigned long)cta, o2n_commit_inside(c, cta) ? "in" : "outside",
                     (unsigned long)hdr, recs, told + 1);
        }
    }
}

/* The shader key: SHA-256 of the control section's first 0x48 bytes (bytes
   0x30..0x33 as zero) and the code area (its length at control +0x44).
   *c1, *c1n: the CPU address and size of the shader's own constants (the
   c1 segment, code area offsets at control +0x40..+0x44), 0 if none. */
static bool shader_key(const NvnShaderData *sd, uint64_t *key, uint64_t *c1, uint32_t *c1n)
{
    *c1 = 0;
    *c1n = 0;
    const uint8_t *ctl = sd->control;
    if (!ctl) {
        return false;
    }
    uint32_t magic, ver, ncode;
    o2n_memcpy(&magic, ctl, 4);
    o2n_memcpy(&ver, ctl + 4, 4);
    o2n_memcpy(&ncode, ctl + 0x44, 4);
    if (magic != 0x98761234u || ver != 0xc9) {
        ONCE("NVN: a shader control section is not NVN2's (magic 0x%x, version 0x%x)", magic,
             ver);
        return false;
    }
    const uint8_t *code = ncode && ncode < (1u << 24) ? o2n_nvn_gpu_to_cpu(sd->data, ncode) : 0;
    if (!code) {
        return false;
    }
    uint32_t c1a;
    o2n_memcpy(&c1a, ctl + 0x40, 4);
    c1a = c1a < ncode ? c1a : ncode;
    if (c1a < ncode) {
        *c1 = (uint64_t)(uintptr_t)(code + c1a);
        *c1n = ncode - c1a;
    }
    uint8_t head[0x48];
    uint64_t hh, same;
    ctl_hashes(ctl, head, &hh, &same);
    bool pre = false;
    if (shader_cache(sd->data, ncode, hh, key, 0, 0, 0, &pre)) {
        if (pre) {
            /* Keyed ahead (code_pool_prekey), set for the first time: the
               prefetch NC_SHADER_SEEN would have asked for (constants kept
               already, code given back already). */
            NvnCall c = {.op = NC_SHADER_SEEN, .a = {0, 0, 0, *key, 0}};
            rpc(&c);
        }
        return true;
    }
    uint64_t cpu = (uint64_t)(uintptr_t)code;
    if (o2n_nvn_code_gone(cpu, ncode)) {
        /* Keyed before and given back since (shader_seen), now under another
           GPU address: its entry kept the CPU address. */
        if (shader_cache_by_cpu(cpu, ncode, same, key)) {
            (void)shader_cache(sd->data, ncode, hh, key, 1, cpu, same, NULL);
            return true;
        }
        static uint32_t gone_logged;
        if (__atomic_fetch_add(&gone_logged, 1, __ATOMIC_RELAXED) < 8) {
            O2N_ERR("NVN: shader code at 0x%lx (0x%x bytes) was given back after it was keyed and "
                    "no key is kept for it: this shader is left unkeyed",
                    (unsigned long)cpu, ncode);
        }
        return false;
    }
    uint64_t k = key_of(head, code, ncode);
    *key = k;
    bool may_go = o2n_nvn_may_drop(cpu);
    if (shader_cache(sd->data, ncode, hh, key, 1, may_go ? cpu : 0, same, NULL)) {
        /* The service thread keeps the shader's own constants (the code
           pages may be given back after this) and gives back the code if
           its entry kept the CPU address (a[4]). */
        NvnCall c = {.op = NC_SHADER_SEEN,
                     .a = {(uint64_t)(uintptr_t)code, ncode, c1a, k, may_go}};
        rpc(&c);
        if (may_go) {
            code_pool_prekey(cpu, ctl);
        }
    }
    return true;
}

static void free_prog(NvnProg *p)
{
    if (p->slot) {
        NvnCall c = {.op = NC_PROG_FREE, .a = {p->slot, 0}};
        rpc(&c);
        p->slot = 0;
    }
}

static bool nvnProgramSetShaders(NvnProg *p, int n, const NvnShaderData *sd)
{
    FIRST("nvnProgramSetShaders");
    if (n < 0 || n > NVN_STAGES) {
        O2N_ERR("NVN: nvnProgramSetShaders with %d stages", n);
        return false;
    }
    free_prog(p);
    uint32_t slot = take_prog_slot();
    if (!slot) {
        ONCE("NVN: program table full");
        return false;
    }
    NvnProgHost *h = nvn_prog_host(slot);
    h->n = (uint32_t)n;
    for (int i = 0; i < n; i++) {
        h->keyed[i] = shader_key(&sd[i], &h->key[i], &h->c1[i], &h->c1n[i]);
        if (!h->keyed[i]) {
            /* Its draws are skipped: the first 8 and every power of two
               after, with the code address (a made-up shader code pool
               address names its pool). */
            static uint32_t unkeyed;
            uint32_t k = __atomic_add_fetch(&unkeyed, 1, __ATOMIC_RELAXED);
            if (k <= 8 || (k & (k - 1)) == 0) {
                uint64_t a = sd[i].data;
                bool named = a - NVN_SHADER_POOL_LO < NVN_SHADER_POOL_HI - NVN_SHADER_POOL_LO;
                O2N_ERR("NVN: shader %d of program %u could not be keyed (%u so far): code "
                        "address 0x%lx (%s %lu), control %s; its draws are skipped",
                        i, slot, k, (unsigned long)a,
                        named ? "made up, shader code pool" : "not made up; pools in use",
                        named ? (unsigned long)((a - (1ull << 40)) >> 32)
                              : (unsigned long)nvn_pools_top(),
                        sd[i].control ? "given" : "missing");
            }
        }
    }
    __atomic_add_fetch(&g_nvn.programs, 1, __ATOMIC_RELAXED);
    p->magic = NVN_PROG_MAGIC;
    p->slot = slot;
    p->nstage = (uint32_t)n;
    if (g_nvn.programs <= 4) {
        O2N_INFO("NVN: program %u: %d stage(s), first key %016lx", slot, n,
                 n && h->keyed[0] ? (unsigned long)h->key[0] : 0ul);
    }
    return true;
}

static void nvnProgramFinalize(NvnProg *p)
{
    free_prog(p);
    p->magic = 0;
}

/* --- windows ------------------------------------------------------------------------------ */

static void nvnWindowBuilderSetDefaults(NvnWinBuilder *b)
{
    FIRST("nvnWindowBuilderSetDefaults");
    void *dev = b->dev; /* games set the device before the defaults */
    o2n_memset(b, 0, sizeof(*b));
    b->dev = dev;
    b->interval = 1;
}

static void nvnWindowBuilderSetDevice(NvnWinBuilder *b, void *d)
{
    b->dev = d;
}

static void nvnWindowBuilderSetNativeWindow(NvnWinBuilder *b, void *w)
{
    b->native = w;
}

static void nvnWindowBuilderSetPresentInterval(NvnWinBuilder *b, int v)
{
    b->interval = v;
}

static void nvnWindowBuilderSetTextures(NvnWinBuilder *b, int n, const NvnTex *const *t)
{
    if (n > NVN_WINDOW_TEXTURES) {
        O2N_ERR("NVN: a window of %d textures; the first %d are used", n, NVN_WINDOW_TEXTURES);
        n = NVN_WINDOW_TEXTURES;
    }
    b->ntex = n;
    for (int i = 0; i < n; i++) {
        b->tex[i] = t[i];
    }
}

static bool nvnWindowInitialize(NvnWin *w, const NvnWinBuilder *b)
{
    FIRST("nvnWindowInitialize");
    o2n_memset(w, 0, sizeof(*w));
    ensure_device();
    uint32_t slot = take_slot(&g_nvn.wins[0].used, sizeof(NvnWinHost), NVN_MAX_WINDOWS);
    if (!slot) {
        O2N_ERR("NVN: more than %u windows", NVN_MAX_WINDOWS);
        return false;
    }
    NvnWinHost *h = &g_nvn.wins[slot - 1];
    h->ntex = b->ntex;
    h->next = 0;
    for (int i = 0; i < NVN_WINDOW_TEXTURES; i++) {
        __atomic_store_n(&h->present_seq[i], 0u, __ATOMIC_RELEASE);
    }
    o2n_memset(h->crop, 0, sizeof(h->crop)); /* none set: the whole texture */
    h->interval = b->interval;
    for (int i = 0; i < b->ntex; i++) {
        h->tex[i] = b->tex[i] && b->tex[i]->magic == NVN_TEX_MAGIC ? b->tex[i]->slot : 0;
    }
    NvnCall c = {.op = NC_WIN_INIT, .a = {slot}, .p = {b->native}};
    if (rpc(&c) != 0) {
        h->used = 0;
        return false;
    }
    w->magic = NVN_WIN_MAGIC;
    w->slot = slot;
    w->ntex = b->ntex;
    w->interval = b->interval;
    w->native = b->native;
    w->nactive = b->nactive > 0 && b->nactive <= b->ntex ? b->nactive : b->ntex;
    return true;
}

static void nvnWindowFinalize(NvnWin *w)
{
    FIRST("nvnWindowFinalize");
    if (w->magic != NVN_WIN_MAGIC) {
        return;
    }
    NvnCall c = {.op = NC_WIN_FINI, .a = {w->slot}};
    rpc(&c);
    w->magic = 0;
}

/* gpu_present_wait = game: the present whose run frees texture i of window
   h for the game, or 0 when it is free now. The console's window gives a
   texture back once the display shows the frame after it; here that is the
   run of the present after the texture's last present (a present runs once
   the display has a swapchain image free, so a game ahead of the display
   waits for it, and one the GPU holds back does not). At least the present
   the next one would wait for in present_room, so the game waits here and
   not inside its frame. Only presents already queued count, so the wait
   always ends. */
static uint32_t acquire_wait_at(const NvnWinHost *h, int i)
{
    NvnPost *p = &g_nvn_post;
    if (!g_nvn_present_game || i < 0 || i >= NVN_WINDOW_TEXTURES ||
        !__atomic_load_n(&p->on, __ATOMIC_ACQUIRE)) {
        return 0;
    }
    uint32_t posted = __atomic_load_n(&p->presents_posted, __ATOMIC_ACQUIRE);
    uint32_t at = posted - (NVN_POST_PRESENTS_AHEAD - 1u);
    uint32_t last = __atomic_load_n(&h->present_seq[i], __ATOMIC_ACQUIRE);
    if (last && (int32_t)(last + 1u - at) > 0) {
        at = last + 1u;
    }
    if ((int32_t)(at - posted) > 0) {
        at = posted;
    }
    uint32_t run = __atomic_load_n(&p->presents_run, __ATOMIC_ACQUIRE);
    return (int32_t)(run - at) >= 0 ? 0 : at;
}

/* The game's window textures are free at once: the replay copies a presented
   texture to the swapchain in queue order, before later commands can write
   it. The sync is marked signalled; with gpu_present_wait = game, signalled
   once the present that frees the texture has run (acquire_wait_at): the game
   waits for the display where it would on the console (a game may pick its
   frame rate by the time it waits there). A present may then wait for a
   swapchain image while later work runs (nvn_dk.c, pending presents); queue
   and command buffer waits on the sync wait for that present (NC_QUEUE_WAIT,
   nvnCommandBufferWaitSync). */
static int nvnWindowAcquireTexture(NvnWin *w, NvnSync *s, int *idx)
{
    if (w->magic != NVN_WIN_MAGIC || !idx) {
        return NVN_WINDOW_ACQUIRE_ERROR;
    }
    NvnWinHost *h = &g_nvn.wins[w->slot - 1];
    /* The first nactive textures rotate (nvnWindowSetNumActiveTextures). */
    int n = w->nactive > 0 && w->nactive < h->ntex ? w->nactive : h->ntex;
    int i = h->next < n ? h->next : 0;
    h->next = n ? (i + 1) % n : 0;
    *idx = i;
    uint32_t ss = sync_slot(s);
    ft_ev(FT_ACQUIRE, ss, 0);
    if (ss) {
        NvnSyncHost *sh = &g_nvn.syncs[ss - 1];
        uint32_t at = acquire_wait_at(h, i);
        if (at) {
            __atomic_store_n(&sh->present_at, at, __ATOMIC_RELAXED);
            __atomic_store_n(&sh->state, 3, __ATOMIC_RELEASE);
            __atomic_store_n(&g_acq_need, at, __ATOMIC_RELEASE);
            __atomic_store_n(&g_acq_tls, tls_self(), __ATOMIC_RELEASE);
        } else {
            __atomic_store_n(&sh->state, 2, __ATOMIC_RELEASE);
        }
    }
    return NVN_WINDOW_ACQUIRE_SUCCESS;
}

static int nvnWindowGetPresentInterval(const NvnWin *w)
{
    return w->interval;
}

static void nvnWindowSetPresentInterval(NvnWin *w, int v)
{
    if (v != w->interval && w->interval > 0) {
        /* The frame rate decision (NvnFeedStat ctl_bins): the frames before
           a change, newest first. */
        static uint32_t told;
        if (__atomic_fetch_add(&told, 1, __ATOMIC_RELAXED) < 48) {
            char line[200];
            size_t len = 0;
            uint32_t n = g_ctl_n < 8 ? g_ctl_n : 8;
            for (uint32_t i = 0; i < n && len < sizeof(line); i++) {
                uint32_t k = (g_ctl_n - 1u - i) & 7u;
                uint64_t a = armTicksToNs(g_ctl_t[k]) / 100000u;
                uint64_t b = armTicksToNs(g_ctl_w[k]) / 100000u;
                len += (size_t)o2n_snprintf(line + len, sizeof(line) - len, "%s%lu.%lu/%lu.%lu",
                                            i ? " " : "", (unsigned long)(a / 10),
                                            (unsigned long)(a % 10), (unsigned long)(b / 10),
                                            (unsigned long)(b % 10));
            }
            O2N_INFO("NVN: the game set its present interval to %d (was %d); its last frames, "
                     "newest first, ms from the end of its window texture wait to the end of "
                     "its next GPU wait / that window wait: %s",
                     v, w->interval, n ? line : "none");
        }
    }
    w->interval = v;
    if (w->magic == NVN_WIN_MAGIC) {
        g_nvn.wins[w->slot - 1].interval = v;
    }
}

static void nvnWindowSetCrop(NvnWin *w, int x, int y, int ww, int hh)
{
    /* The first few, with the caller: where a title's picture size comes
       from (a render size patch starts there). */
    static uint32_t told;
    if (__atomic_fetch_add(&told, 1, __ATOMIC_RELAXED) < 4) {
        O2N_INFO("NVN: nvnWindowSetCrop(%d, %d, %dx%d) called from 0x%lx", x, y, ww, hh,
                 (unsigned long)(uintptr_t)__builtin_return_address(0));
    }
    w->crop[0] = x;
    w->crop[1] = y;
    w->crop[2] = ww;
    w->crop[3] = hh;
    if (w->magic == NVN_WIN_MAGIC) {
        NvnWinHost *h = &g_nvn.wins[w->slot - 1];
        h->crop[0] = x;
        h->crop[1] = y;
        h->crop[2] = ww;
        h->crop[3] = hh;
    }
}

/* --- the present gate (o2n/pgate.h) ----------------------------------------
 *
 * The game's present_gate instruction runs once at each frame's start on the
 * thread that presents. o2n_nvn_present_gate picks whether that frame is
 * shown, from k (frames per shown frame), which the service thread sets from
 * the shown frames' timing (nvn_dk.c). Submits that thread makes during a
 * frame that is not shown carry NVN_SUBMIT_UNSHOWN: their replay leaves out
 * the drawing (nvn_dk.c unshown_drops). */
uint32_t g_pg_k = 1;          /* frames per shown frame (service thread writes) */
uint32_t g_pg_kmax = O2N_PGATE_KMAX; /* the most the game's skip mode takes (boot) */
static bool g_pg_on;          /* game.ini has a present gate (boot) */
static uint32_t g_pg_seen;    /* a gated frame began since the last present */
static uint64_t g_pg_thread;  /* the gate's thread (its TLS pointer); 0: no frame yet */
static uint32_t g_pg_skip;    /* the gate's thread is in a frame that is not shown */
static uint32_t g_pg_group;   /* frames the next present ends */
static uint64_t g_pg_show_t0; /* the gate's thread's CPU ticks when its shown frame began; 0: none */
static O2nPgateFrames g_pg_frames; /* the gate's thread */
uint64_t g_pg_keep[O2N_PGATE_KEEP_MAX]; /* present_gate_keep (boot) */
uint32_t g_pg_nkeep;

void o2n_nvn_pgate_setup(uint32_t fps_limit, uint32_t k_max, const uint64_t *keep, uint32_t n)
{
    g_pg_on = true;
    g_pg_nkeep = n < O2N_PGATE_KEEP_MAX ? n : O2N_PGATE_KEEP_MAX;
    for (uint32_t i = 0; i < g_pg_nkeep; i++) {
        g_pg_keep[i] = keep[i];
    }
    g_pg_kmax = o2n_pgate_k_max(k_max);
    __atomic_store_n(&g_pg_k, o2n_pgate_k_min(fps_limit, g_pg_kmax), __ATOMIC_RELEASE);
}

bool nvn_pgate_on(void)
{
    return g_pg_on;
}

void nvn_pgate_cycle(uint64_t *waited, uint64_t *forced)
{
    *waited = __atomic_load_n(&g_pg_frames.waited, __ATOMIC_RELAXED);
    *forced = __atomic_load_n(&g_pg_frames.forced, __ATOMIC_RELAXED);
}

uint32_t nvn_pgate_group(void)
{
    /* Taken once: a present with no gated frame since the last one (a
       loading screen, a menu that does not run the gate) ends no group. */
    return g_pg_on ? __atomic_exchange_n(&g_pg_group, 0u, __ATOMIC_ACQ_REL) : 0;
}

static bool steps_shows_next(void);

void o2n_nvn_present_gate(uint64_t *reg)
{
    uint64_t me = tls_self();
    uint64_t was = __atomic_load_n(&g_pg_thread, __ATOMIC_ACQUIRE);
    if (was != me) {
        __atomic_store_n(&g_pg_thread, me, __ATOMIC_RELEASE);
        static uint32_t lines;
        if (lines++ < 4) {
            O2N_INFO("NVN: present gate: frame %lu begins on %s thread (k %u)",
                     (unsigned long)g_pg_frames.frames + 1, was ? "another" : "its",
                     __atomic_load_n(&g_pg_k, __ATOMIC_RELAXED));
        }
    }
    /* The register holds the game's own choice (o2n/pgate.h). */
    bool show;
    const bool steps = steps_shows_next();
    if (steps) {
        /* The frame before took several steps (frame steps). Such frames are
           all shown, so this one is, whatever k, and it ends no group: it is
           the next frame of several steps, or (the game left its play) a
           shown frame of one step, which the fps limit's wait paces. */
        o2n_pgate_restart(&g_pg_frames);
        show = true;
    } else {
        __atomic_store_n(&g_pg_seen, 1u, __ATOMIC_RELEASE);
        show = o2n_pgate_frame(&g_pg_frames, __atomic_load_n(&g_pg_k, __ATOMIC_ACQUIRE),
                               (*reg & 0xFFu) != 0);
        if (show) {
            __atomic_store_n(&g_pg_group, g_pg_frames.last_group, __ATOMIC_RELEASE);
        }
    }
    *reg = (*reg & ~0xFFull) | (show ? 1u : 0u);
    if (show) {
        /* The shown frame's own CPU time runs from here to its present
           (gfx.h present_show_cpu). */
        uint64_t t = 0;
        g_pg_show_t0 = R_SUCCEEDED(svcGetInfo(&t, InfoType_ThreadTickCount, CUR_THREAD_HANDLE,
                                              UINT64_MAX))
                           ? t
                           : 0;
    }
    __atomic_store_n(&g_pg_skip, show ? 0u : 1u, __ATOMIC_RELEASE);
    ft_gate(show, steps);
}

/* --- frame steps (o2n/pgate.h) -----------------------------------------------
 *
 * The game's frame_steps instruction runs once at the start of each frame in
 * which the profile's code runs the game's step several times, on the
 * thread that presents. o2n_nvn_frame_steps gives the steps, from the time
 * since the frame before began. The present that ends such a frame is held
 * for the refreshes fps_limit asks for and gets no fps_limit sleep
 * (nvnQueuePresentTexture).
 *
 * Beside a present gate (a game may have the gate in its menus and steps
 * in play), the gate shows the frame that begins after a frame of several
 * steps (o2n_nvn_present_gate), so every such frame is shown. A frame the
 * gate began as not shown stays the gate's: its submits so far were left
 * out, so the game must not show it. The hook gives 0 for it, the profile's
 * code runs one step, and the gate is asked again.
 *
 * The time counts only from one such frame to the next: after a frame the
 * profile's code called one of one step (O2N_STEPS_ASK_ONE), or when the
 * game presented more than once since the hook's last hit, frames of
 * another kind lay between (the gate's, a menu's), each with its own step,
 * and the frame starts again at the least. */
static bool g_fs_on;        /* game.ini has a frame_steps line (boot) */
static O2nSteps g_fs;       /* the hook's thread; the frame pacing report reads its counts */
static uint64_t g_fs_last;  /* the system tick at the last such frame's start; 0: none yet */
static uint32_t g_fs_frame; /* the steps of the frame the next present ends; 0: not such a frame */
static uint32_t g_fs_cur;   /* the steps of the frame in progress; 0: not such a frame */
static uint32_t g_fs_next;  /* the present gate shows the frame that begins next */
static uint32_t g_fs_presents; /* presents since the hook's last hit */

/* Frames of one step by where the profile's code says they come from (the
   low half of O2N_STEPS_ASK_ONE, such as the frame tick's caller, an
   offset in nro0; 0: not said), and frames that could take several steps
   but the gate began as not shown. The hook's thread adds; the frame pacing
   report takes the counts. A place first seen when every slot is taken
   counts as other. */
#define FS_WHERE 16u
static uint32_t g_fs_where[FS_WHERE], g_fs_where_n[FS_WHERE];
static uint32_t g_fs_where_none, g_fs_where_other, g_fs_skipped;

static void steps_where_note(uint32_t where)
{
    if (!where) {
        __atomic_fetch_add(&g_fs_where_none, 1u, __ATOMIC_RELAXED);
        return;
    }
    for (uint32_t i = 0; i < FS_WHERE; i++) {
        uint32_t w = __atomic_load_n(&g_fs_where[i], __ATOMIC_ACQUIRE);
        if (!w) { /* only this thread fills a slot */
            __atomic_store_n(&g_fs_where[i], where, __ATOMIC_RELEASE);
            w = where;
        }
        if (w == where) {
            __atomic_fetch_add(&g_fs_where_n[i], 1u, __ATOMIC_RELAXED);
            return;
        }
    }
    __atomic_fetch_add(&g_fs_where_other, 1u, __ATOMIC_RELAXED);
}

uint32_t nvn_steps_where_take(uint32_t *where, uint32_t *n, uint32_t max, uint32_t *none,
                              uint32_t *other, uint32_t *skipped)
{
    uint32_t got = 0;
    for (uint32_t i = 0; i < FS_WHERE; i++) {
        uint32_t w = __atomic_load_n(&g_fs_where[i], __ATOMIC_ACQUIRE);
        uint32_t c = w ? __atomic_exchange_n(&g_fs_where_n[i], 0u, __ATOMIC_RELAXED) : 0;
        if (c && got < max) {
            where[got] = w;
            n[got++] = c;
        }
    }
    *none = __atomic_exchange_n(&g_fs_where_none, 0u, __ATOMIC_RELAXED);
    *other = __atomic_exchange_n(&g_fs_where_other, 0u, __ATOMIC_RELAXED);
    *skipped = __atomic_exchange_n(&g_fs_skipped, 0u, __ATOMIC_RELAXED);
    return got;
}

/* The present gate's side: true once after each frame of several steps. */
static bool steps_shows_next(void)
{
    return g_fs_on && __atomic_exchange_n(&g_fs_next, 0u, __ATOMIC_ACQ_REL) != 0;
}

void o2n_nvn_frame_steps_setup(uint32_t fps_limit, uint32_t k_max)
{
    o2n_steps_init(&g_fs, fps_limit, k_max);
    g_fs_on = true;
}

void o2n_nvn_frame_steps(uint64_t *reg)
{
    const uint64_t ask = *reg >> 32;
    if (ask == O2N_STEPS_ASK_NOW) { /* any thread */
        *reg = __atomic_load_n(&g_fs_cur, __ATOMIC_ACQUIRE);
        return;
    }
    if (!g_fs_on) {
        *reg = 1;
        return;
    }
    uint32_t presents = __atomic_exchange_n(&g_fs_presents, 0u, __ATOMIC_ACQ_REL);
    if (ask == O2N_STEPS_ASK_ONE || __atomic_load_n(&g_pg_skip, __ATOMIC_ACQUIRE)) {
        if (ask == O2N_STEPS_ASK_ONE) {
            steps_where_note((uint32_t)*reg);
        } else {
            __atomic_fetch_add(&g_fs_skipped, 1u, __ATOMIC_RELAXED);
        }
        *reg = 0;
        __atomic_store_n(&g_fs_cur, 0u, __ATOMIC_RELEASE);
        g_fs_last = 0; /* the next frame of several steps starts at the least */
        return;
    }
    uint64_t now = armGetSystemTick();
    uint64_t took_us = 0;
    if (g_fs_last && presents <= 1) {
        took_us = armTicksToNs(now - g_fs_last) / 1000u;
        took_us = took_us ? took_us : 1; /* 0 means the first frame */
    }
    g_fs_last = now ? now : 1;
    uint32_t k = o2n_steps_next(&g_fs, took_us);
    ft_ev(FT_STEPS, k, took_us < UINT32_MAX ? (uint32_t)took_us : UINT32_MAX);
    *reg = k;
    __atomic_store_n(&g_fs_frame, k, __ATOMIC_RELEASE);
    __atomic_store_n(&g_fs_cur, k, __ATOMIC_RELEASE);
    __atomic_store_n(&g_fs_next, 1u, __ATOMIC_RELEASE);
    /* Held by the present interval: no fps_limit sleep (present_limit). */
    __atomic_store_n(&g_pg_seen, 1u, __ATOMIC_RELEASE);
}

bool nvn_steps_on(void)
{
    return g_fs_on;
}

void nvn_steps_counts(uint64_t by_k[O2N_PGATE_KMAX + 1], uint64_t *gaps, uint32_t *k_min,
                      uint32_t *k_max)
{
    for (uint32_t i = 0; i <= O2N_PGATE_KMAX; i++) {
        by_k[i] = __atomic_load_n(&g_fs.by_k[i], __ATOMIC_RELAXED);
    }
    *gaps = __atomic_load_n(&g_fs.gaps, __ATOMIC_RELAXED);
    *k_min = g_fs.k_min;
    *k_max = g_fs.k_max;
}

/* The steps of the frame this present ends (0: not a frame of several
   steps). Taken once, as the gate's group is. */
static uint32_t steps_take(void)
{
    return g_fs_on ? __atomic_exchange_n(&g_fs_frame, 0u, __ATOMIC_ACQ_REL) : 0;
}

/* --- the scene GPU time (game.ini scene_gpu_time) ----------------------------
 *
 * The game's dynamic-resolution controller reads a frame's GPU time from a
 * register; with dynamic resolution the hook gives it the runtime's own
 * figure, which the service thread sets for each shown frame it timed
 * (nvn_dk.c sgt_note): with the present gate the game's timestamps of a
 * frame that is not shown hold only its copies and compute, and the
 * controller would see a heavy and a light frame by turns.
 *
 * The figure comes some presents late (the frame pacing reads a frame's
 * timestamps FP_LAG presents on). A controller that acts after a few frames
 * over its budget would act again on the same old frames, down to its floor.
 * With the line's hold, the hook keeps the controller's count as the line
 * describes it (over: one down, from 0 at most; under: one up; else 0) and,
 * when the count says the controller acts, gives the hold figure (inside the
 * controller's dead band) until the frames presented after that are timed.
 * A hold for under-budget frames waits for the first one for over-budget
 * frames: until the controller has made the scene smaller, it has nothing to
 * grow back to, and what it does at full size with spare time is its own.
 * One thread runs the controller (the game's frame thread). */
#define SGT_REFRESH_NS 16666667ull
uint64_t g_sgt_ns;    /* the figure (service thread writes; 0: none yet) */
uint64_t g_sgt_of;    /* the present it timed (service thread) */
uint64_t g_sgt_now;   /* presents so far: the next present's number (service thread) */
uint32_t g_sgt_fps;   /* the fps limit aimed for (boot; 0: off) */
uint32_t g_sgt_aim = 100; /* scene_aim (boot) */
uint64_t g_sgt_reads, g_sgt_holds[2]; /* hook hits that got a figure; holds (over, under) */
static uint64_t g_sgt_over, g_sgt_under, g_sgt_hold; /* boot: figures in ns, 0: no hold */
static uint32_t g_sgt_over_n, g_sgt_under_n;         /* boot */
static uint64_t g_sgt_hold_to;                       /* frame thread */
static O2nSgtCount g_sgt_count;                      /* frame thread */

void o2n_nvn_scene_gpu_time_setup(uint32_t fps_limit, uint32_t aim, const O2nSceneGpuHold *hold)
{
    g_sgt_aim = aim >= 50 && aim <= 100 ? aim : 100;
    if (hold && hold->over_n && hold->under_n) {
        g_sgt_over = SGT_REFRESH_NS * hold->over / 1000u;
        g_sgt_under = SGT_REFRESH_NS * hold->under / 1000u;
        g_sgt_hold = SGT_REFRESH_NS * hold->hold / 1000u;
        g_sgt_over_n = hold->over_n;
        g_sgt_under_n = hold->under_n;
    }
    __atomic_store_n(&g_sgt_fps, fps_limit, __ATOMIC_RELEASE);
}

void o2n_nvn_scene_gpu_time(uint64_t *reg)
{
    if (!__atomic_load_n(&g_sgt_fps, __ATOMIC_ACQUIRE)) {
        return;
    }
    uint64_t of = __atomic_load_n(&g_sgt_of, __ATOMIC_ACQUIRE);
    uint64_t ns = __atomic_load_n(&g_sgt_ns, __ATOMIC_ACQUIRE);
    if (!ns) {
        return;
    }
    __atomic_add_fetch(&g_sgt_reads, 1, __ATOMIC_RELAXED);
    if (!g_sgt_hold) {
        *reg = ns;
        return;
    }
    if (of < g_sgt_hold_to) {
        ns = g_sgt_hold;
    }
    *reg = ns;
    int side = o2n_sgt_step(&g_sgt_count, ns, g_sgt_over, g_sgt_under, g_sgt_over_n,
                            g_sgt_under_n);
    if (side < 0) {
        return;
    }
    /* Until a frame presented after the next present is timed: the frame
       now being made may still have the old size. */
    g_sgt_hold_to = __atomic_load_n(&g_sgt_now, __ATOMIC_ACQUIRE) + 1;
    __atomic_add_fetch(&g_sgt_holds[side], 1, __ATOMIC_RELAXED);
}

/* --- the live scene size (game.ini scene_size live.lo/live.hi) ---------------
 *
 * For a game without a resolution controller of its own, the runtime picks
 * the scene size (o2n/livesize.h) and the profile's code reads it from
 * g_live_word: the width in its low 32 bits, the height in the high, one
 * aligned 64-bit word, so a read never sees half of a change. It starts at
 * the render size; with dynamic resolution the presenting game thread moves
 * it at each present from the scene GPU time figure, which the service
 * thread sets for each shown frame it timed (nvn_dk.c sgt_note). A change
 * made at a present is for the frames made after it: the present of the
 * first of them comes after those posted and not yet run (at most
 * NVN_POST_PRESENTS_AHEAD) and this one, and figures of earlier presents
 * are of the old size. */
uint64_t g_live_word __attribute__((aligned(8)));
uint32_t g_live_on; /* dynamic: the controller moves the size (boot) */
uint64_t g_live_moves[2]; /* steps down and up so far */
static O2nLiveSize g_live;

uint64_t o2n_nvn_live_addr(void)
{
    return (uint64_t)(uintptr_t)&g_live_word;
}

void o2n_nvn_live_setup(uint32_t rw, uint32_t rh, uint32_t fw, uint32_t fh, uint32_t sw,
                        uint32_t sh, bool dynamic)
{
    o2n_live_init(&g_live, rw, rh, dynamic ? fw : rw, dynamic ? fh : rh, sw, sh);
    __atomic_store_n(&g_live_word, o2n_live_size(&g_live), __ATOMIC_RELEASE);
    __atomic_store_n(&g_live_on, g_live.steps ? 1u : 0u, __ATOMIC_RELEASE);
}

/* The presenting game thread, at each present. */
static void live_step(void)
{
    if (!__atomic_load_n(&g_live_on, __ATOMIC_ACQUIRE)) {
        return;
    }
    uint64_t of = __atomic_load_n(&g_sgt_of, __ATOMIC_ACQUIRE);
    uint64_t ns = __atomic_load_n(&g_sgt_ns, __ATOMIC_ACQUIRE);
    uint64_t now = __atomic_load_n(&g_sgt_now, __ATOMIC_ACQUIRE);
    uint32_t at = g_live.at;
    if (!o2n_live_note(&g_live, ns, SGT_REFRESH_NS, of, now + NVN_POST_PRESENTS_AHEAD + 2u)) {
        return;
    }
    uint64_t sz = o2n_live_size(&g_live);
    __atomic_store_n(&g_live_word, sz, __ATOMIC_RELEASE);
    bool down = g_live.at > at;
    uint64_t n = __atomic_add_fetch(&g_live_moves[down ? 0 : 1], 1, __ATOMIC_RELAXED);
    if (n <= 8 || (n & (n - 1)) == 0) {
        O2N_INFO("NVN: live scene size: %ux%u (step %s %u: a frame read as %lu.%lu ms of a "
                 "60 Hz refresh)",
                 (unsigned)(sz & 0xFFFFFFFFu), (unsigned)(sz >> 32), down ? "down" : "up",
                 (unsigned)n, (unsigned long)(ns / 1000000), (unsigned long)(ns / 100000 % 10));
    }
}

/* The flags of a submit from this thread now. */
static uint64_t pgate_submit_flags(void)
{
    if (!g_pg_on || !__atomic_load_n(&g_pg_skip, __ATOMIC_ACQUIRE) ||
        tls_self() != __atomic_load_n(&g_pg_thread, __ATOMIC_ACQUIRE)) {
        return 0;
    }
    return NVN_SUBMIT_UNSHOWN;
}

/* The frame this thread is in, for gpu_sync_ahead: 1 the present gate's
   thread in a frame that is shown (or before its first gated frame), 2 in
   one that is not shown, 0 another thread or no gate. */
static uint32_t pgate_frame(void)
{
    if (!g_pg_on || tls_self() != __atomic_load_n(&g_pg_thread, __ATOMIC_ACQUIRE)) {
        return 0;
    }
    return __atomic_load_n(&g_pg_skip, __ATOMIC_ACQUIRE) ? 2 : 1;
}

/* --- frame trace (diagnostics) -----------------------------------------------------
 *
 * With diagnostics on: the game's queue and sync calls in order, with
 * their times, over three pairs of the present gate's frames, logged
 * FT_ROUNDS times in a run, and over six frames of several steps
 * (frame_steps), FT_SROUNDS times. It shows where the game's sync waits
 * sit between its fences, its recordings and its submits, so what a wait
 * protects (gpu_sync_ahead answers some early). Recordings begun and
 * ended and mapped ranges flushed are counted between those calls. The
 * service thread adds when its replay of each submit ended and when each
 * present's swapchain image came, with how long each took: a present
 * that waits for an image holds back the submits queued behind it. */
typedef struct {
    uint64_t tick, tls;
    uint64_t first, last;       /* the counted calls before it: their first and last tick */
    uint32_t cnt[FT_COUNTED][2]; /* by kind: other threads, the gate's thread */
    uint32_t a, b, kind;
} FtEv;
#define FT_EVENTS 512u
#define FT_ROUNDS 4u
#define FT_SROUNDS 2u
#define FT_GATES 7u /* the gate calls of a round: three pairs of frames and the next */
/* The gate's frames a round begins after; the frames of several steps a
   round of theirs begins after. */
static const uint32_t k_ft_at[FT_ROUNDS] = {3000, 5000, 8000, 12000};
static const uint32_t k_ft_steps_at[FT_SROUNDS] = {1500, 4000};
static FtEv g_ft_ev[FT_EVENTS];
static uint32_t g_ft_n, g_ft_on, g_ft_round, g_ft_gates;
static uint32_t g_ft_sround, g_ft_steps; /* rounds of frames of several steps; such frames */
static bool g_ft_kind_steps;             /* the round in progress is of such frames */
static uint32_t g_ft_cnt[FT_COUNTED][2];
static uint64_t g_ft_first, g_ft_last;

static void ft_count(uint32_t kind)
{
    if (!__atomic_load_n(&g_ft_on, __ATOMIC_ACQUIRE)) {
        return;
    }
    uint64_t t = armGetSystemTick();
    uint64_t none = 0;
    __atomic_compare_exchange_n(&g_ft_first, &none, t, false, __ATOMIC_ACQ_REL,
                                __ATOMIC_ACQUIRE);
    __atomic_store_n(&g_ft_last, t, __ATOMIC_RELEASE);
    bool gate = tls_self() == __atomic_load_n(&g_pg_thread, __ATOMIC_ACQUIRE);
    __atomic_add_fetch(&g_ft_cnt[kind][gate], 1, __ATOMIC_RELAXED);
}

static void ft_ev(uint32_t kind, uint32_t a, uint32_t b)
{
    if (!__atomic_load_n(&g_ft_on, __ATOMIC_ACQUIRE)) {
        return;
    }
    uint32_t i = __atomic_fetch_add(&g_ft_n, 1, __ATOMIC_ACQ_REL);
    if (i >= FT_EVENTS) {
        return;
    }
    FtEv *e = &g_ft_ev[i];
    e->tick = armGetSystemTick();
    e->tls = tls_self();
    e->first = __atomic_exchange_n(&g_ft_first, 0, __ATOMIC_ACQ_REL);
    e->last = __atomic_load_n(&g_ft_last, __ATOMIC_ACQUIRE);
    for (uint32_t k = 0; k < FT_COUNTED; k++) {
        e->cnt[k][0] = __atomic_exchange_n(&g_ft_cnt[k][0], 0, __ATOMIC_ACQ_REL);
        e->cnt[k][1] = __atomic_exchange_n(&g_ft_cnt[k][1], 0, __ATOMIC_ACQ_REL);
    }
    e->a = a;
    e->b = b;
    e->kind = kind;
}

static void ft_print(void)
{
    uint32_t n = g_ft_n < FT_EVENTS ? g_ft_n : FT_EVENTS;
    if (!n) {
        return;
    }
    uint64_t gate = __atomic_load_n(&g_pg_thread, __ATOMIC_ACQUIRE);
    uint64_t t0 = g_ft_ev[0].tick;
    O2N_INFO("frame trace %u: %u calls from %s %u on%s (times from its start; "
             "calls of other threads are marked)",
             g_ft_round + g_ft_sround + 1, n,
             g_ft_kind_steps ? "the frame of several steps" : "the gate's frame", g_ft_ev[0].b,
             n == FT_EVENTS ? "; the table was full" : "");
/* (A call counted on another thread can come just before the first one.) */
#define FT_US(t) ((unsigned long)((t) > t0 ? armTicksToNs((t) - t0) / 1000u : 0))
#define FT_MS(t) FT_US(t) / 1000u, FT_US(t) % 1000u
    static const char *const k_res[4] = {"already signalled", "signalled", "timed out",
                                         "failed"};
    for (uint32_t i = 0; i < n; i++) {
        const FtEv *e = &g_ft_ev[i];
        const uint32_t (*c)[2] = e->cnt;
        if (c[0][0] | c[0][1] | c[1][0] | c[1][1] | c[2][0] | c[2][1]) {
            O2N_INFO("frame trace:   +%lu.%03lu to +%lu.%03lu ms: recordings begun %u (%u on the "
                     "gate's thread), ended %u (%u); mapped ranges flushed %u (%u)",
                     FT_MS(e->first ? e->first : e->last), FT_MS(e->last),
                     c[FT_REC_BEGIN][0] + c[FT_REC_BEGIN][1], c[FT_REC_BEGIN][1],
                     c[FT_REC_END][0] + c[FT_REC_END][1], c[FT_REC_END][1],
                     c[FT_FLUSH][0] + c[FT_FLUSH][1], c[FT_FLUSH][1]);
        }
        const char *who = e->tls == gate ? "" : " (another thread)";
        switch (e->kind) {
        case FT_GATE:
            if (g_ft_kind_steps) {
                O2N_INFO("frame trace: +%lu.%03lu ms gate: frame %u of several steps begins%s",
                         FT_MS(e->tick), e->b, who);
            } else {
                O2N_INFO("frame trace: +%lu.%03lu ms gate: frame %u %s%s", FT_MS(e->tick), e->b,
                         e->a ? "is shown" : "is not shown", who);
            }
            break;
        case FT_STEPS:
            O2N_INFO("frame trace: +%lu.%03lu ms frame steps: %u step(s), %u.%03u ms after the "
                     "last such frame began%s",
                     FT_MS(e->tick), e->a, e->b / 1000u, e->b % 1000u, who);
            break;
        case FT_SV_ACQUIRE:
            O2N_INFO("frame trace: +%lu.%03lu ms service thread: a present's swapchain image "
                     "(%u) came after %u.%03u ms",
                     FT_MS(e->tick), e->b, e->a / 1000u, e->a % 1000u);
            break;
        case FT_SV_REPLAY:
            O2N_INFO("frame trace: +%lu.%03lu ms service thread: replay of a submit of %u "
                     "list(s) ended after %u.%03u ms",
                     FT_MS(e->tick), e->a, e->b / 1000u, e->b % 1000u);
            break;
        case FT_SV_CPU:
            O2N_INFO("frame trace: +%lu.%03lu ms service thread: that replay ran %u.%03u ms on "
                     "the CPU and waited %u.%03u ms for command memory",
                     FT_MS(e->tick), e->a / 1000u, e->a % 1000u, e->b / 1000u, e->b % 1000u);
            break;
        case FT_SV_GPU:
            O2N_INFO("frame trace: +%lu.%03lu ms service thread: that replay handed work to the "
                     "GPU %u time(s) in %u.%03u ms and made %u GPU block(s) in %u.%03u ms",
                     FT_MS(e->tick), e->a >> 24, (e->a & 0xFFFFFFu) / 1000u,
                     (e->a & 0xFFFFFFu) % 1000u, e->b >> 24, (e->b & 0xFFFFFFu) / 1000u,
                     (e->b & 0xFFFFFFu) % 1000u);
            break;
        case FT_SV_LOAD:
            O2N_INFO("frame trace: +%lu.%03lu ms service thread: that replay loaded %u "
                     "shader(s) in %u.%03u ms (%u.%03u ms of it reading the shader pack)",
                     FT_MS(e->tick), e->a >> 24, (e->a & 0xFFFFFFu) / 1000u,
                     (e->a & 0xFFFFFFu) % 1000u, e->b / 1000u, e->b % 1000u);
            break;
        case FT_SV_FRAME:
            O2N_INFO("frame trace: +%lu.%03lu ms service thread: the frame presented %u.%03u ms "
                     "before this kept the GPU busy %u.%03u ms",
                     FT_MS(e->tick), e->b / 1000u, e->b % 1000u, e->a / 1000u, e->a % 1000u);
            break;
        case FT_FENCE:
            O2N_INFO("frame trace: +%lu.%03lu ms fence for sync %u%s%s", FT_MS(e->tick), e->a,
                     e->b ? " (in a shown frame)" : "", who);
            break;
        case FT_WAIT:
            O2N_INFO("frame trace: +%lu.%03lu ms wait for sync %u, up to %u ms: its last fence "
                     "came from a %s, %u of its fences queued and not run%s%s",
                     FT_MS(e->tick), e->a, e->b >> 16,
                     e->b & 2 ? "shown frame" : "frame not shown or another thread",
                     e->b >> 8 & 0xff, e->b & 1 ? "; a wait of a frame not shown" : "", who);
            break;
        case FT_WAITED:
            O2N_INFO("frame trace: +%lu.%03lu ms the wait ends: %s after %u.%03u ms%s",
                     FT_MS(e->tick), k_res[e->a & 3], e->b / 1000u, e->b % 1000u, who);
            break;
        case FT_QWAIT:
            O2N_INFO("frame trace: +%lu.%03lu ms the queue waits for sync %u%s", FT_MS(e->tick),
                     e->a, who);
            break;
        case FT_SUBMIT:
            O2N_INFO("frame trace: +%lu.%03lu ms submit of %u list(s)%s%s", FT_MS(e->tick), e->a,
                     e->b & NVN_SUBMIT_UNSHOWN ? ", frame not shown" : "", who);
            break;
        case FT_ACQUIRE:
            O2N_INFO("frame trace: +%lu.%03lu ms window texture acquired (sync %u)%s",
                     FT_MS(e->tick), e->a, who);
            break;
        case FT_PRESENT:
            O2N_INFO("frame trace: +%lu.%03lu ms present%s", FT_MS(e->tick), who);
            break;
        default:
            O2N_INFO("frame trace: +%lu.%03lu ms queue finish%s", FT_MS(e->tick), who);
            break;
        }
    }
#undef FT_MS
#undef FT_US
}

/* The gate's hook, each frame: begins a round at a frame that is not shown
   (so the pairs line up), or at a frame that follows one of several steps
   (steps: such frames are all shown), and ends it FT_GATES gate calls on. */
static void ft_gate(bool show, bool steps)
{
    if (!g_o2n_gfx.diagnostics) {
        return;
    }
    if (steps) {
        g_ft_steps++;
    }
    if (!g_ft_on) {
        const bool gate_round = g_ft_round < FT_ROUNDS && !show &&
                                g_pg_frames.frames >= k_ft_at[g_ft_round];
        const bool steps_round = g_ft_sround < FT_SROUNDS && steps &&
                                 g_ft_steps >= k_ft_steps_at[g_ft_sround];
        if (!gate_round && !steps_round) {
            return;
        }
        g_ft_kind_steps = !gate_round;
        g_ft_n = 0;
        g_ft_gates = 0;
        __atomic_store_n(&g_ft_on, 1u, __ATOMIC_RELEASE);
    }
    ft_ev(FT_GATE, show, g_ft_kind_steps ? g_ft_steps : (uint32_t)g_pg_frames.frames);
    if (++g_ft_gates < FT_GATES) {
        return;
    }
    __atomic_store_n(&g_ft_on, 0u, __ATOMIC_RELEASE);
    ft_print();
    if (g_ft_kind_steps) {
        g_ft_sround++;
    } else {
        g_ft_round++;
    }
}

void nvn_ft_service(uint32_t what, uint32_t a, uint32_t b)
{
    static const uint8_t kind[] = {
        [NVN_FT_SV_ACQUIRE] = FT_SV_ACQUIRE, [NVN_FT_SV_REPLAY] = FT_SV_REPLAY,
        [NVN_FT_SV_CPU] = FT_SV_CPU,         [NVN_FT_SV_GPU] = FT_SV_GPU,
        [NVN_FT_SV_LOAD] = FT_SV_LOAD,       [NVN_FT_SV_FRAME] = FT_SV_FRAME,
    };
    if (what && what < sizeof(kind)) {
        ft_ev(kind[what], a, b);
    }
}

bool nvn_ft_active(void)
{
    return __atomic_load_n(&g_ft_on, __ATOMIC_ACQUIRE) != 0;
}

/* The fps_limit setting: the presenting game thread waits for its slot in
   a fixed schedule before the present goes to the service thread, so the
   service thread, which every game thread shares, never waits for it. A
   present that ends gated frames needs no wait: the gate's k is the limit
   there (60 / fps_limit refreshes a shown frame, which the present
   interval holds: nvn_dk.c present_frame). The same for a present that ends
   a frame of several steps (frame_steps). Presents with no such frame since
   the last (loading screens, menus that do not run the gate) get the plain
   limit. With gpu_present_wait = game and a present interval that already
   holds the game to the limit or below (60 refreshes a second), the game
   waits for its window texture instead: a wait here would count in the
   game's own frame time, which a game may read to pick its frame rate. */
static void present_limit(int32_t interval)
{
    static O2nFpsLimit lim;
    uint32_t fps = g_o2n_gfx.fps_limit;
    if (!fps || ((g_pg_on || g_fs_on) && __atomic_exchange_n(&g_pg_seen, 0u, __ATOMIC_ACQ_REL))) {
        return;
    }
    if (g_nvn_present_game && interval > 0 && (uint64_t)interval * fps >= 60u &&
        __atomic_load_n(&g_nvn_post.on, __ATOMIC_ACQUIRE)) {
        return;
    }
    if (!lim.interval) {
        lim.interval = armGetSystemTickFreq() / fps;
        O2N_INFO("NVN: frames limited to %u a second (fps_limit)", fps);
    }
    uint64_t wait = o2n_fps_limit_wait(&lim, armGetSystemTick());
    if (wait) {
        svcSleepThread((int64_t)armTicksToNs(wait));
        __atomic_add_fetch(&g_o2n_gfx.limit_ticks, wait, __ATOMIC_RELAXED);
    }
}

/* game.ini present_pacing = on (set at boot; o2n_nvn_set_present_pacing).
   After a game present is queued, the presenting thread sleeps, so that the
   game's next frame begins, and reads its input, later: when the service
   thread's present waits for a swapchain image, the frame was done that much
   before the display could take it. o2n_pace_step (o2n/fpsblock.h) moves the
   sleep from the image waits it sees (up to two presents later) and from
   presents late for their refresh (more than a quarter of a frame after the
   one before: fps_limit, or 60 a second); a present more than two frames
   after the last starts its window of waits again, and is not late. With the
   present gate it sleeps after the present that ends a group (frames not
   shown do not present). The sleep counts as fps_limit sleep: it is not the
   frame's work (dynamic resolution, the frame pacing report). */
static bool g_pace_on;

void o2n_nvn_set_present_pacing(bool on)
{
    g_pace_on = on;
}

bool o2n_nvn_present_pacing(void)
{
    return g_pace_on;
}

static void present_pace(void)
{
    if (!g_pace_on) {
        return;
    }
    static uint32_t seen;
    static uint64_t last;
    static O2nPace pace;
    uint32_t fps = g_o2n_gfx.fps_limit ? g_o2n_gfx.fps_limit : 60u;
    uint32_t period_us = 1000000u / fps;
    uint64_t now = armGetSystemTick();
    uint64_t gap_us = last ? armTicksToNs(now - last) / 1000u : 0;
    last = now;
    bool late = false;
    if (gap_us > 2u * (uint64_t)period_us) {
        o2n_pace_restart(&pace);
    } else if (gap_us > (uint64_t)period_us + period_us / 4u) {
        late = true;
    }
    uint32_t seq = __atomic_load_n(&g_o2n_gfx.acq_seq, __ATOMIC_ACQUIRE);
    bool has_wait = seq != seen;
    uint64_t w_us = 0;
    if (has_wait) {
        seen = seq;
        w_us = armTicksToNs(__atomic_load_n(&g_o2n_gfx.acq_wait, __ATOMIC_RELAXED)) / 1000u;
    }
    uint32_t d_us = o2n_pace_step(&pace, has_wait, w_us, late, period_us);
    __atomic_store_n(&g_o2n_gfx.pace_now_us, d_us, __ATOMIC_RELAXED);
    __atomic_store_n(&g_o2n_gfx.pace_backoffs, pace.backoffs, __ATOMIC_RELAXED);
    if (!d_us) {
        return;
    }
    uint64_t t0 = armGetSystemTick();
    svcSleepThread((int64_t)d_us * 1000);
    uint64_t slept = armGetSystemTick() - t0;
    __atomic_add_fetch(&g_o2n_gfx.pace_ticks, slept, __ATOMIC_RELAXED);
    __atomic_add_fetch(&g_o2n_gfx.pace_presents, 1u, __ATOMIC_RELAXED);
    __atomic_add_fetch(&g_o2n_gfx.limit_ticks, slept, __ATOMIC_RELAXED);
}

static void nvnQueuePresentTexture(NvnQueue *q, NvnWin *w, int idx)
{
    FIRST("nvnQueuePresentTexture");
    if (!queue_slot(q) || w->magic != NVN_WIN_MAGIC) {
        return;
    }
    ft_ev(FT_PRESENT, 0, 0);
    w->presents++;
    /* Which thread presents, for the freeze samples (stall.c); checked
       again every 256 presents in case another thread takes over. */
    if ((w->presents & 255) == 1) {
        uint64_t tid = 0;
        if (svcGetThreadId(&tid, CUR_THREAD_HANDLE) == 0) {
            __atomic_store_n(&g_o2n_gfx.present_tid, tid, __ATOMIC_RELAXED);
        }
    }
    /* The gate times this thread's SVCs (the frame pacing report). */
    __atomic_store_n(&g_o2n_frame_tls, tls_self(), __ATOMIC_RELAXED);
    /* The presenting thread's own CPU time from one present to the next
       (the frame pacing report): close to the time between presents, that
       thread is what limits the frame rate; its waits and the fps_limit
       sleep do not count. */
    static uint64_t last_cpu, last_tid;
    uint64_t cpu = 0, tid = 0;
    if (R_SUCCEEDED(svcGetInfo(&cpu, InfoType_ThreadTickCount, CUR_THREAD_HANDLE, UINT64_MAX)) &&
        R_SUCCEEDED(svcGetThreadId(&tid, CUR_THREAD_HANDLE))) {
        if (tid == last_tid && cpu >= last_cpu) {
            __atomic_add_fetch(&g_o2n_gfx.present_cpu, cpu - last_cpu, __ATOMIC_RELAXED);
        }
        if (g_pg_on && g_pg_show_t0 && tls_self() == __atomic_load_n(&g_pg_thread, __ATOMIC_ACQUIRE)) {
            if (cpu >= g_pg_show_t0) {
                __atomic_add_fetch(&g_o2n_gfx.present_show_cpu, cpu - g_pg_show_t0,
                                   __ATOMIC_RELAXED);
            }
            g_pg_show_t0 = 0;
        }
        last_cpu = cpu;
        last_tid = tid;
    }
    const NvnWinHost *wh = &g_nvn.wins[w->slot - 1];
    int32_t interval = wh->interval;
    present_limit(interval);
    live_step();
    if (g_pg_on && tls_self() == __atomic_load_n(&g_pg_thread, __ATOMIC_ACQUIRE)) {
        /* A present ends the frame: a frame the gate did not show never
           presents, so this only guards against a game that does. */
        __atomic_store_n(&g_pg_skip, 0u, __ATOMIC_RELEASE);
    }
    /* The gate group this present ends is taken now: queued, the present
       may run after the gate has begun the next frame. So are the window's
       crop and present interval (as the console takes them at the present):
       a[2] holds the interval above the texture index, a[4] and a[5] the
       crop (x, y and width, height). A frame of several steps (frame_steps)
       is held for the refreshes fps_limit asks for, whatever a gate said
       before it; its steps go along for the frame pacing report. */
    uint64_t hold = nvn_pgate_group();
    uint32_t steps = steps_take();
    if (g_fs_on) {
        __atomic_add_fetch(&g_fs_presents, 1u, __ATOMIC_RELAXED);
    }
    if (steps) {
        hold = NVN_PRESENT_PACK(g_fs.k_min, steps);
    }
    NvnCall c = {.op = NC_PRESENT,
                 .a = {q->slot, w->slot, (uint32_t)idx | (uint64_t)(uint32_t)interval << 32,
                       hold,
                       (uint32_t)wh->crop[0] | (uint64_t)(uint32_t)wh->crop[1] << 32,
                       (uint32_t)wh->crop[2] | (uint64_t)(uint32_t)wh->crop[3] << 32}};
    present_room();
    if (!post(&c, NULL, 0, 3)) {
        rpc(&c);
    }
    present_pace();
}

/* --- command buffers ------------------------------------------------------------------------ */

#define CB(c) ((O2nNvnCmd *)(c))

static bool nvnCommandBufferInitialize(O2nNvnCmd *c, void *d)
{
    FIRST("nvnCommandBufferInitialize");
    o2n_nvn_cmd_init(c, d);
    return true;
}

static void nvnCommandBufferFinalize(O2nNvnCmd *c)
{
    if (c->drops) {
        O2N_ERR("NVN: a command buffer dropped %u record(s) for lack of memory", c->drops);
    }
    o2n_nvn_cmd_fini(c);
}

static void nvnCommandBufferSetMemoryCallback(O2nNvnCmd *c, O2nNvnMemCb cb)
{
    o2n_nvn_cmd_set_callback(c, cb);
}

static void nvnCommandBufferSetMemoryCallbackData(O2nNvnCmd *c, void *d)
{
    o2n_nvn_cmd_set_callback_data(c, d);
}

static void nvnCommandBufferAddCommandMemory(O2nNvnCmd *c, const NvnPool *p, int64_t off,
                                             size_t n)
{
    if (p && off >= 0 && (uint64_t)off < p->size && (uint64_t)off + n > p->size) {
        /* A chunk that runs past the pool's end: a game engine may round
           every chunk up to 0x200 bytes, the pool's last one too (0x1c0
           bytes at 0x1e40 of 0x2000 added as 0x200), and the Switch 2
           driver does not check. The part inside the pool is used; refused
           whole, the command buffer would drop records. */
        static uint32_t clipped;
        if (__atomic_fetch_add(&clipped, 1, __ATOMIC_RELAXED) < 4) {
            O2N_INFO("NVN: command memory runs past its pool (pool %u of 0x%lx bytes, offset "
                     "0x%lx, size 0x%lx): the 0x%lx bytes inside it are used",
                     p->slot, (unsigned long)p->size, (unsigned long)off, (unsigned long)n,
                     (unsigned long)(p->size - (uint64_t)off));
        }
        n = (size_t)(p->size - (uint64_t)off);
    }
    if (!p || off < 0 || (uint64_t)off + n > p->size) {
        static uint32_t told;
        if (__atomic_fetch_add(&told, 1, __ATOMIC_RELAXED) < 4) {
            O2N_ERR("NVN: command memory outside its pool (pool %u of 0x%lx bytes, %s; offset "
                    "0x%lx, size 0x%lx); called from 0x%lx",
                    p ? p->slot : 0, (unsigned long)(p ? p->size : 0),
                    !p ? "null" : p->magic == NVN_POOL_MAGIC ? "initialized" : "not initialized",
                    (unsigned long)off, (unsigned long)n,
                    (unsigned long)(uintptr_t)__builtin_return_address(0));
        }
        return;
    }
    NvnPoolHost *h = pool_host(p);
    if (h && !__atomic_load_n(&h->cmdmem, __ATOMIC_RELAXED)) {
        __atomic_store_n(&h->cmdmem, true, __ATOMIC_RELAXED);
    }
    o2n_nvn_cmd_add_command(c, p->mem + off, n);
}

static void nvnCommandBufferAddControlMemory(O2nNvnCmd *c, void *m, size_t n)
{
    o2n_nvn_cmd_add_control(c, m, n);
}

static void nvnCommandBufferBeginRecording(O2nNvnCmd *c)
{
    ft_count(FT_REC_BEGIN);
    o2n_nvn_cmd_begin(c);
}

static uint64_t nvnCommandBufferEndRecording(O2nNvnCmd *c)
{
    ft_count(FT_REC_END);
    uint64_t h = o2n_nvn_cmd_end(c);
    if (!h) {
        ONCE("NVN: a recording ended with no control memory for its end; handle 0");
    }
    return h;
}

static size_t nvnCommandBufferGetCommandMemoryUsed(const O2nNvnCmd *c)
{
    return (size_t)c->cmd_used;
}

static size_t nvnCommandBufferGetControlMemoryUsed(const O2nNvnCmd *c)
{
    return (size_t)c->ctl_used;
}

static void nvnCommandBufferSetRecordingMode(O2nNvnCmd *c, int mode)
{
    (void)c;
    /* The recorder here has one record format, so the mode is ignored. What
       the modes change on the Switch 2 is not known; the mode the game asks
       for is logged once. */
    NOTE_ONCE("NVN: command buffer recording mode %d requested; ignored (the recorder has one "
              "mode)",
              mode);
}

/* NVN2: which pipeline the next draws use. The Switch 2 driver writes the
   mode into a 3D class method (0xe26, then 0 into 0xe3e). Games pass 0 for
   programs without a mesh stage, 1 with task and mesh stages and 2 with a
   mesh stage only, after each program bind. 0 is the vertex pipeline, the
   only one the Switch 1 GPU has: nothing to do. The others need mesh shaders,
   which the Switch 1 GPU lacks: said once (the draws of such programs are
   left out by DrawMeshTasks). */
static void nvnCommandBufferSetGeometryProcessingMode(O2nNvnCmd *c, int mode)
{
    (void)c;
    if (mode != 0) {
        static bool once;
        if (!__atomic_exchange_n(&once, true, __ATOMIC_RELAXED)) {
            O2N_ERR("NVN: geometry processing mode %d (a mesh shader pipeline): no mesh "
                    "shaders on the Switch 1 GPU; the vertex pipeline stays",
                    mode);
        }
    }
}

static void nvnCommandBufferSetCopyRowStride(O2nNvnCmd *c, int64_t s)
{
    c->copy_row = s;
}

static void nvnCommandBufferSetCopyImageStride(O2nNvnCmd *c, int64_t s)
{
    c->copy_image = s;
}

#define PUT(c, op, T) ((T *)o2n_nvn_cmd_put(CB(c), op, sizeof(T)))

static void target(RecTarget *t, const NvnTex *tex, const NvnView *v)
{
    t->tex = tex && tex->magic == NVN_TEX_MAGIC ? tex->slot : 0;
    t->reserved = 0;
    if (v) {
        o2n_memcpy(&t->view, v, sizeof(t->view));
    } else {
        o2n_memset(&t->view, 0, sizeof(t->view));
    }
}

static void nvnCommandBufferSetRenderTargets(O2nNvnCmd *c, int n, const NvnTex *const *ct,
                                             const NvnView *const *cv, const NvnTex *dt,
                                             const NvnView *dv)
{
    if (n < 0 || n > 8) {
        n = n < 0 ? 0 : 8;
    }
    RecRenderTargets *r = PUT(c, OP_RENDER_TARGETS, RecRenderTargets);
    if (!r) {
        return;
    }
    r->ncolor = (uint32_t)n;
    r->reserved = 0;
    tiled_drop(dt, true);
    for (int i = 0; i < n && ct; i++) {
        tiled_drop(ct[i], true);
    }
    target(&r->depth, dt, dv);
    for (int i = 0; i < 8; i++) {
        target(&r->color[i], i < n && ct ? ct[i] : 0, i < n && cv ? cv[i] : 0);
    }
}

static void put_floats(O2nNvnCmd *c, uint32_t op, int first, int n, const float *v, int per)
{
    if (n <= 0 || first < 0 || first + n > 16 || !v) {
        return;
    }
    RecFloats *r = o2n_nvn_cmd_put(c, op, 8 + (uint32_t)(n * per) * 4);
    if (!r) {
        return;
    }
    r->first = (uint32_t)first;
    r->n = (uint32_t)n;
    o2n_memcpy(r->v, v, (size_t)(n * per) * 4);
}

/* With diagnostics on, the first 16 viewport sizes at least 320 wide and
   near 16:9 (a scene, not a shadow map or a cube face): where
   the game set each (lr, then its callers from fp; raw addresses, as game
   threads may not name modules: subtract the log's "mapped main at"), to
   find the code that picks a scene size. */
static void viewport_seen(const float *v, uint64_t lr, const void *fp)
{
    static uint32_t seen[16], nseen;
    uint32_t key = (uint32_t)v[2] << 16 | ((uint32_t)v[3] & 0xffff);
    uint32_t n = __atomic_load_n(&nseen, __ATOMIC_RELAXED);
    float d = v[2] * 9.0f - v[3] * 16.0f;
    if (!g_o2n_gfx.diagnostics || v[2] < 320.0f || n >= 16 || d * d > v[2] * v[2] * 2.0f) {
        return;
    }
    for (uint32_t i = 0; i < n; i++) {
        if (seen[i] == key) {
            return;
        }
    }
    uint32_t i = __atomic_fetch_add(&nseen, 1, __ATOMIC_RELAXED);
    if (i >= 16) {
        return;
    }
    seen[i] = key;
    uint64_t up[NVN_TEX_CALLERS] = {0};
    game_callers(fp, up, NVN_TEX_CALLERS);
    O2N_INFO("NVN: viewport %ux%u at %u,%u first set from 0x%lx < 0x%lx < 0x%lx < 0x%lx < "
             "0x%lx (raw addresses)",
             (unsigned)v[2], (unsigned)v[3], (unsigned)v[0], (unsigned)v[1], (unsigned long)lr,
             (unsigned long)up[0], (unsigned long)up[1], (unsigned long)up[2],
             (unsigned long)up[3]);
}

static void nvnCommandBufferSetViewports(O2nNvnCmd *c, int first, int n, const float *v)
{
    if (first == 0 && n > 0) {
        viewport_seen(v, (uint64_t)(uintptr_t)__builtin_return_address(0),
                      __builtin_frame_address(0));
    }
    put_floats(c, OP_VIEWPORTS, first, n, v, 4);
}

static void nvnCommandBufferSetViewport(O2nNvnCmd *c, int x, int y, int w, int h)
{
    float v[4] = {(float)x, (float)y, (float)w, (float)h};
    viewport_seen(v, (uint64_t)(uintptr_t)__builtin_return_address(0),
                  __builtin_frame_address(0));
    put_floats(c, OP_VIEWPORTS, 0, 1, v, 4);
}

static void nvnCommandBufferSetDepthRanges(O2nNvnCmd *c, int first, int n, const float *r)
{
    put_floats(c, OP_DEPTH_RANGES, first, n, r, 2);
}

static void nvnCommandBufferSetDepthRange(O2nNvnCmd *c, float n_, float f)
{
    float r[2] = {n_, f};
    put_floats(c, OP_DEPTH_RANGES, 0, 1, r, 2);
}

static void nvnCommandBufferSetScissors(O2nNvnCmd *c, int first, int n, const int *r)
{
    put_floats(c, OP_SCISSORS, first, n, (const float *)r, 4);
}

static void nvnCommandBufferSetScissor(O2nNvnCmd *c, int x, int y, int w, int h)
{
    int r[4] = {x, y, w, h};
    put_floats(c, OP_SCISSORS, 0, 1, (const float *)r, 4);
}

static void nvnCommandBufferClearColor(O2nNvnCmd *c, int index, const float *rgba, int mask)
{
    RecClearColor *r = PUT(c, OP_CLEAR_COLOR, RecClearColor);
    if (!r) {
        return;
    }
    r->index = (uint32_t)index;
    r->mask = (uint32_t)mask;
    o2n_memcpy(r->rgba, rgba, 16);
}

static void nvnCommandBufferClearDepthStencil(O2nNvnCmd *c, float depth, uint32_t dmask,
                                              int stencil, int smask)
{
    RecClearDs *r = PUT(c, OP_CLEAR_DS, RecClearDs);
    if (!r) {
        return;
    }
    r->depth = depth;
    r->depth_mask = dmask;
    r->stencil = (uint32_t)stencil;
    r->stencil_mask = (uint32_t)smask;
}

static void nvnCommandBufferBindProgram(O2nNvnCmd *c, const NvnProg *p, int stages)
{
    RecProgram *r = PUT(c, OP_PROGRAM, RecProgram);
    if (!r) {
        return;
    }
    r->prog = p && p->magic == NVN_PROG_MAGIC ? p->slot : 0;
    r->stages = (uint32_t)stages;
}

static void put_buffer(O2nNvnCmd *c, uint32_t op, int st, int i, uint64_t a, size_t n)
{
    static bool noted[3];
    RecBuffer *r = PUT(c, op, RecBuffer);
    if (!r) {
        return;
    }
    uint32_t k = op == OP_UBO ? 0 : op == OP_SSBO ? 1 : 2;
    static const char *const what[3] = {"uniform buffer bind", "storage buffer bind",
                                        "vertex buffer bind"};
    r->stage = (uint32_t)st;
    r->slot = (uint32_t)i;
    r->addr = game_buf_addr(a, n, what[k], &noted[k]);
    r->size = n;
}

static void nvnCommandBufferBindUniformBuffer(O2nNvnCmd *c, int st, int i, uint64_t a, size_t n)
{
    put_buffer(c, OP_UBO, st, i, a, n);
}

static void nvnCommandBufferBindStorageBuffer(O2nNvnCmd *c, int st, int i, uint64_t a, size_t n)
{
    put_buffer(c, OP_SSBO, st, i, a, n);
}

static void nvnCommandBufferBindVertexBuffer(O2nNvnCmd *c, int i, uint64_t a, size_t n)
{
    put_buffer(c, OP_VBUF, 0, i, a, n);
}

static void put_handle(O2nNvnCmd *c, uint32_t op, int st, int i, uint64_t h)
{
    RecHandle *r = PUT(c, op, RecHandle);
    if (!r) {
        return;
    }
    r->stage = (uint32_t)st;
    r->slot = (uint32_t)i;
    r->handle = h;
}

static void nvnCommandBufferBindTexture(O2nNvnCmd *c, int st, int i, uint64_t h)
{
    put_handle(c, OP_TEXTURE, st, i, h);
}

static void nvnCommandBufferBindImage(O2nNvnCmd *c, int st, int i, uint64_t h)
{
    put_handle(c, OP_IMAGE, st, i, h);
}

static void put_words(O2nNvnCmd *c, uint32_t op, int n, const void *w, uint32_t per)
{
    if (n < 0 || n > 32) {
        return;
    }
    RecWords *r = o2n_nvn_cmd_put(c, op, 8 + (uint32_t)n * per * 4);
    if (!r) {
        return;
    }
    r->n = (uint32_t)n;
    r->reserved = 0;
    if (n) {
        o2n_memcpy(r->words, w, (size_t)n * per * 4);
    }
}

/* NVN2 push constants: (command buffer, block, byte offset, size, data), as
   games call it (an upscaler may push the size of its target and two
   rectangles). The bytes go into block `block` of the graphics stages' or of
   compute's group (RecPush). */
static void *put_defer(O2nNvnCmd *c, uint32_t op, size_t payload, size_t at, size_t n,
                       const void *src);

static void push_const(O2nNvnCmd *c, uint16_t compute, uint64_t block, uint64_t off, uint64_t n,
                       const void *data, bool defer)
{
    uint64_t at = block * O2N_PUSH_BLOCK + off;
    if (!data || !n || block >= O2N_PUSH_GROUP / O2N_PUSH_BLOCK || off >= O2N_PUSH_GROUP ||
        at >= O2N_PUSH_GROUP || n > O2N_PUSH_GROUP - at || ((at | n) & 3)) {
        ONCE("NVN: push constants into block %lu at 0x%lx (0x%lx bytes): outside the 8 blocks "
             "of 0x100 bytes or not in whole words; dropped",
             (unsigned long)block, (unsigned long)off, (unsigned long)n);
        return;
    }
    if (defer) {
        o2n_nvn_cmd_split(c);
    }
    RecPush *r = defer ? put_defer(c, OP_PUSH_CONST, sizeof(RecPush) + n, sizeof(RecPush), n, data)
                       : o2n_nvn_cmd_put(c, OP_PUSH_CONST, sizeof(RecPush) + (uint32_t)n);
    if (r) {
        r->compute = compute;
        r->offset = (uint16_t)at;
        r->size = (uint32_t)n;
        if (!defer) {
            o2n_memcpy(r->data, data, (size_t)n);
        }
    }
}

static void nvnCommandBufferPushGraphicsConstants(O2nNvnCmd *c, uint64_t block, uint64_t off,
                                                  uint64_t n, const void *data)
{
    push_const(c, 0, block, off, n, data, false);
}

static void nvnCommandBufferPushGraphicsConstantsDeferred(O2nNvnCmd *c, uint64_t block,
                                                          uint64_t off, uint64_t n,
                                                          const void *data)
{
    push_const(c, 0, block, off, n, data, true);
}

static void nvnCommandBufferPushComputeConstants(O2nNvnCmd *c, uint64_t block, uint64_t off,
                                                 uint64_t n, const void *data)
{
    push_const(c, 1, block, off, n, data, false);
}

static void nvnCommandBufferPushComputeConstantsDeferred(O2nNvnCmd *c, uint64_t block,
                                                         uint64_t off, uint64_t n,
                                                         const void *data)
{
    push_const(c, 1, block, off, n, data, true);
}

static void nvnCommandBufferBindVertexAttribState(O2nNvnCmd *c, int n,
                                                  const NvnVertexAttribState *s)
{
    put_words(c, OP_VATTRIB, n, s, 1);
}

static void nvnCommandBufferBindVertexStreamState(O2nNvnCmd *c, int n,
                                                  const NvnVertexStreamState *s)
{
    put_words(c, OP_VSTREAM, n, s, 2);
}

static void nvnCommandBufferBindBlendState(O2nNvnCmd *c, const NvnBlendState *s)
{
    put_words(c, OP_BLEND, 1, s, 2);
}

static void nvnCommandBufferBindColorState(O2nNvnCmd *c, const NvnColorState *s)
{
    put_words(c, OP_COLOR, 1, s, 1);
}

static void nvnCommandBufferBindChannelMaskState(O2nNvnCmd *c, const NvnChannelMaskState *s)
{
    put_words(c, OP_CHMASK, 1, s, 1);
}

static void nvnCommandBufferBindDepthStencilState(O2nNvnCmd *c, const NvnDepthStencilState *s)
{
    put_words(c, OP_DEPTH_STENCIL, 1, s, 2);
}

static void nvnCommandBufferBindPolygonState(O2nNvnCmd *c, const NvnPolygonState *s)
{
    put_words(c, OP_POLYGON, 1, s, 1);
}

static void nvnCommandBufferBindMultisampleState(O2nNvnCmd *c, const NvnMultisampleState *s)
{
    put_words(c, OP_MULTISAMPLE, 1, s, 2);
}

static void put_pool(O2nNvnCmd *c, uint32_t op, const NvnDescPool *dp)
{
    if (!dp || dp->magic != NVN_DPOOL_MAGIC) {
        ONCE("NVN: binding an uninitialized texture or sampler pool");
        return;
    }
    /* 32-byte descriptors (texture and sampler alike). */
    uint64_t gpu =
        data_addr(dp->pool, dp->off, (uint64_t)(dp->n > 0 ? dp->n : 1) * 32u, false);
    RecPool *r = PUT(c, op, RecPool);
    if (!r) {
        return;
    }
    r->addr = gpu;
    r->n = (uint32_t)dp->n;
    r->reserved = 0;
}

static void nvnCommandBufferSetTexturePool(O2nNvnCmd *c, const NvnDescPool *p)
{
    put_pool(c, OP_TEX_POOL, p);
}

static void nvnCommandBufferSetSamplerPool(O2nNvnCmd *c, const NvnDescPool *p)
{
    put_pool(c, OP_SAMP_POOL, p);
}

static void put_draw(O2nNvnCmd *c, int pr, int first, int n, int bi, int inst)
{
    RecDraw *r = PUT(c, OP_DRAW, RecDraw);
    if (!r) {
        return;
    }
    r->prim = (uint32_t)pr;
    r->first = (uint32_t)first;
    r->count = (uint32_t)n;
    r->base_instance = (uint32_t)bi;
    r->instances = (uint32_t)inst;
    r->reserved = 0;
}

static void nvnCommandBufferDrawArrays(O2nNvnCmd *c, int pr, int first, int n)
{
    put_draw(c, pr, first, n, 0, 1);
}

static void nvnCommandBufferDrawArraysInstanced(O2nNvnCmd *c, int pr, int first, int n, int bi,
                                                int inst)
{
    put_draw(c, pr, first, n, bi, inst);
}

/* Bytes per index of NVN index type it (unsigned byte, short, int). */
static uint64_t idx_size(int it)
{
    return it == 0 ? 1 : it == 1 ? 2 : 4;
}

/* The index bytes from ib that indexed draws whose arguments lie at the
   game's address ind (nd of them, stride apart: count, instance count,
   first index, ...) read, from the arguments as the CPU sees them now; 1
   when they cannot be read here or name bytes no pool holds whole. The GPU
   may write the arguments later (a culling pass may set the instance
   counts). */
static uint64_t ind_idx_bytes(uint64_t ib, uint64_t ind, int it, uint32_t nd, uint64_t stride)
{
    uint64_t off = 0, hi = 0;
    bool cross;
    if (!cpu_grain_hit(ind) || gpu_given(ind)) {
        return 1; /* a GPU address: its bytes are not at that number on the CPU */
    }
    uint32_t slot = cpu_pool(ind, (nd - 1) * stride + 12, &off, &cross);
    if (!slot || (g_nvn.pools[slot - 1].flags & NVN_POOL_CPU_NO_ACCESS)) {
        return 1;
    }
    for (uint32_t i = 0; i < nd; i++) {
        const volatile uint32_t *w = (const volatile uint32_t *)(uintptr_t)(ind + i * stride);
        uint64_t end = ((uint64_t)w[2] + w[0]) * idx_size(it);
        hi = end > hi ? end : hi;
    }
    if (!hi || !cpu_pool(ib, hi, &off, &cross)) {
        return 1;
    }
    return hi;
}

static void put_draw_idx(O2nNvnCmd *c, int pr, int it, int n, uint64_t ib, int bv, int bi,
                         int inst)
{
    static bool noted;
    RecDrawIdx *r = PUT(c, OP_DRAW_IDX, RecDrawIdx);
    if (!r) {
        return;
    }
    /* Over all the indices the draw reads: the GPU block picked for its
       first byte alone can end before the last index. */
    ib = game_idx_addr(ib, n > 0 ? (uint64_t)n * idx_size(it) : 1,
                       "indexed draw's index buffer", &noted);
    r->prim = (uint32_t)pr;
    r->type = (uint32_t)it;
    r->count = (uint32_t)n;
    r->base_vertex = bv;
    r->base_instance = (uint32_t)bi;
    r->instances = (uint32_t)inst;
    r->ib = ib;
}

static void nvnCommandBufferDrawElements(O2nNvnCmd *c, int pr, int it, int n, uint64_t ib)
{
    put_draw_idx(c, pr, it, n, ib, 0, 0, 1);
}

static void nvnCommandBufferDrawElementsBaseVertex(O2nNvnCmd *c, int pr, int it, int n,
                                                   uint64_t ib, int bv)
{
    put_draw_idx(c, pr, it, n, ib, bv, 0, 1);
}

static void nvnCommandBufferDrawElementsInstanced(O2nNvnCmd *c, int pr, int it, int n,
                                                  uint64_t ib, int bv, int bi, int inst)
{
    put_draw_idx(c, pr, it, n, ib, bv, bi, inst);
}

static bool g_noted_ind, g_noted_ind_ib;

static void nvnCommandBufferDrawArraysIndirect(O2nNvnCmd *c, int pr, uint64_t ind)
{
    RecDrawIndirect *r = PUT(c, OP_DRAW_INDIRECT, RecDrawIndirect);
    if (r) {
        r->prim = (uint32_t)pr;
        r->type = 0;
        r->ib = 0;
        r->indirect = game_buf_addr(ind, 16, "indirect draw's arguments", &g_noted_ind);
    }
}

static void nvnCommandBufferDrawElementsIndirect(O2nNvnCmd *c, int pr, int it, uint64_t ib,
                                                 uint64_t ind)
{
    RecDrawIndirect *r = PUT(c, OP_DRAW_IDX_INDIRECT, RecDrawIndirect);
    if (r) {
        r->prim = (uint32_t)pr;
        r->type = (uint32_t)it;
        r->ib = game_idx_addr(ib, ind_idx_bytes(ib, ind, it, 1, 20),
                              "indirect draw's index buffer", &g_noted_ind_ib);
        r->indirect = game_buf_addr(ind, 20, "indirect draw's arguments", &g_noted_ind);
    }
}

static void nvnCommandBufferDispatchCompute(O2nNvnCmd *c, int x, int y, int z)
{
    RecWords *r = o2n_nvn_cmd_put(c, OP_DISPATCH, 8 + 12);
    if (r) {
        r->n = 3;
        r->words[0] = (uint32_t)x;
        r->words[1] = (uint32_t)y;
        r->words[2] = (uint32_t)z;
    }
}

static void nvnCommandBufferBarrier(O2nNvnCmd *c, int bits)
{
    RecWords *r = o2n_nvn_cmd_put(c, OP_BARRIER, 8 + 4);
    if (r) {
        r->n = 1;
        r->words[0] = (uint32_t)bits;
    }
}

static void nvnCommandBufferFenceSync(O2nNvnCmd *c, NvnSync *s, int cond, int flags)
{
    (void)cond;
    (void)flags;
    uint32_t slot = sync_slot(s);
    RecWords *r = o2n_nvn_cmd_put(c, OP_FENCE, 8 + 4);
    if (r) {
        r->n = 1;
        r->words[0] = slot;
        if (slot) {
            /* A wait on it waits for queued work from now on: the submit
               of this command buffer may be queued (NvnSyncHost). */
            __atomic_store_n(&g_nvn.syncs[slot - 1].cmd_fenced, 1u, __ATOMIC_RELEASE);
            sync_fenced(slot);
        }
    }
}

static void nvnCommandBufferWaitSync(O2nNvnCmd *c, const NvnSync *s)
{
    uint32_t slot = sync_slot(s);
    /* A window texture's sync whose present may still wait for a swapchain
       image (gpu_present_wait = game): the replay cannot run that present in
       the middle of a submit, so the recording thread waits for it here. */
    if (slot && __atomic_load_n(&g_nvn.syncs[slot - 1].state, __ATOMIC_ACQUIRE) == 3) {
        (void)present_sync_wait(&g_nvn.syncs[slot - 1], UINT64_MAX);
    }
    RecWords *r = o2n_nvn_cmd_put(c, OP_WAIT, 8 + 4);
    if (r) {
        r->n = 1;
        r->words[0] = slot;
    }
}

/* The bytes a copy between a buffer and region rg of texture t touches in
   the buffer (o2n_copy_extent): the copy strides, or the region packed. 0
   when the format has no image format. */
static uint64_t t2b_bytes(const NvnTex *t, const NvnCopyRegion *rg, int64_t row, int64_t image)
{
    const O2nNvnFormat *nf = t && t->magic == NVN_TEX_MAGIC ? o2n_nvn_format(t->format) : NULL;
    uint32_t bw = 0, bh = 0;
    uint32_t bpb = nf ? o2n_dk_format_block(nf->image, &bw, &bh) : 0;
    return rg ? o2n_copy_extent(rg->width, rg->height, rg->depth, bw, bh, bpb, row, image) : 0;
}

static void nvnCommandBufferCopyBufferToBuffer(O2nNvnCmd *c, uint64_t src, uint64_t dst, size_t n,
                                               int flags)
{
    static bool noted_src, noted_dst;
    src = game_buf_addr(src, n, "CopyBufferToBuffer source", &noted_src);
    dst = game_buf_addr(dst, n, "CopyBufferToBuffer destination", &noted_dst);
    watch_copied(dst, n);
    tiled_copied(dst, n);
    RecCopyBuf *r = PUT(c, OP_COPY_BUF, RecCopyBuf);
    if (r) {
        r->src = src;
        r->dst = dst;
        r->size = n;
        r->flags = (uint32_t)flags;
        r->reserved = 0;
    }
}

static void nvnCommandBufferCopyBufferToTexture(O2nNvnCmd *c, uint64_t src, const NvnTex *t,
                                                const NvnView *v, const NvnCopyRegion *rg,
                                                int flags)
{
    static bool noted;
    src = game_buf_addr(src, t2b_bytes(t, rg, c->copy_row, c->copy_image),
                        "CopyBufferToTexture source", &noted);
    tex_gpu_written(t, "a GPU buffer-to-texture copy");
    RecCopyB2T *r = PUT(c, OP_COPY_B2T, RecCopyB2T);
    if (!r) {
        return;
    }
    r->src = src;
    r->row = c->copy_row;
    r->image = c->copy_image;
    target(&r->dst, t, v);
    o2n_memcpy(&r->r, rg, sizeof(r->r));
    r->flags = (uint32_t)flags;
}

/* A whole level of a block-compressed texture copied into the same level
   of one some levels larger (o2n/levelshift.h): the copy goes to the level
   of the source's size. False: the source has no such level and the copy
   is left out. */
static bool t2t_level(const NvnTex *s, const RecTarget *st, const NvnCopyRegion *sr,
                      const NvnTex *d, RecTarget *dt, NvnCopyRegion *dr)
{
    if (!st->tex || !dt->tex || ((st->view.set | dt->view.set) & NVN_VIEW_FORMAT)) {
        return true;
    }
    uint32_t sbw, sbh, dbw, dbh, n = 0;
    uint32_t sl = (st->view.set & NVN_VIEW_LEVELS) ? st->view.base_level : 0;
    uint32_t dl = (dt->view.set & NVN_VIEW_LEVELS) ? dt->view.base_level : 0;
    o2n_nvn_block_size(s->format, &sbw, &sbh);
    o2n_nvn_block_size(d->format, &dbw, &dbh);
    if (sbw * sbh < 2 || sbw != dbw || sbh != dbh || sl != dl || s->width < 1 || s->height < 1 ||
        d->width < 1 || d->height < 1 || sr->x || sr->y || dr->x || dr->y ||
        sr->depth != dr->depth ||
        (uint32_t)sr->width != o2n_ls_side((uint32_t)s->width, sl) ||
        (uint32_t)sr->height != o2n_ls_side((uint32_t)s->height, sl) ||
        (uint32_t)dr->width != o2n_ls_side((uint32_t)d->width, dl) ||
        (uint32_t)dr->height != o2n_ls_side((uint32_t)d->height, dl)) {
        return true;
    }
    switch (o2n_level_shift((uint32_t)s->width, (uint32_t)s->height,
                            (uint32_t)(s->levels > 0 ? s->levels : 1), (uint32_t)d->width,
                            (uint32_t)d->height, (uint32_t)(d->levels > 0 ? d->levels : 1), sl,
                            &n)) {
    case O2N_LS_ASIS:
        return true;
    case O2N_LS_DROP:
        return false;
    }
    dt->view.set |= NVN_VIEW_LEVELS;
    dt->view.base_level = (uint8_t)(dl + n);
    dt->view.nlevels = 1;
    dr->width = sr->width;
    dr->height = sr->height;
    tex_skip(d, n);
    return true;
}

/* A texture-to-texture copy record; mark: REC_T2T_* (who made it). */
static void t2t_put(O2nNvnCmd *c, const NvnTex *s, const NvnView *sv, const NvnCopyRegion *sr,
                    const NvnTex *d, const NvnView *dv, const NvnCopyRegion *dr, int flags,
                    uint32_t mark)
{
    RecTarget st, dt;
    NvnCopyRegion dreg;
    target(&st, s, sv);
    target(&dt, d, dv);
    o2n_memcpy(&dreg, dr, sizeof(dreg));
    if (mark == REC_T2T_COPY && !t2t_level(s, &st, sr, d, &dt, &dreg)) {
        return;
    }
    tex_gpu_written(d, "a GPU texture-to-texture copy");
    RecCopyT2T *r = PUT(c, OP_COPY_T2T, RecCopyT2T);
    if (!r) {
        return;
    }
    o2n_memcpy(&r->src, &st, sizeof(r->src));
    o2n_memcpy(&r->dst, &dt, sizeof(r->dst));
    o2n_memcpy(&r->sr, sr, sizeof(r->sr));
    o2n_memcpy(&r->dr, &dreg, sizeof(r->dr));
    r->flags = (uint32_t)flags;
    r->mark = mark;
}

static void nvnCommandBufferCopyTextureToTexture(O2nNvnCmd *c, const NvnTex *s,
                                                 const NvnView *sv, const NvnCopyRegion *sr,
                                                 const NvnTex *d, const NvnView *dv,
                                                 const NvnCopyRegion *dr, int flags)
{
    t2t_put(c, s, sv, sr, d, dv, dr, flags, REC_T2T_COPY);
}

static void nvnCommandBufferCopyTextureToBuffer(O2nNvnCmd *c, const NvnTex *t, const NvnView *v,
                                                const NvnCopyRegion *rg, uint64_t dst, int flags)
{
    uint64_t n = t2b_bytes(t, rg, c->copy_row, c->copy_image);
    static bool noted;
    dst = game_buf_addr(dst, n, "CopyTextureToBuffer destination", &noted);
    if (n) {
        watch_copied(dst, n);
        tiled_copied(dst, n);
    }
    RecCopyT2B *r = PUT(c, OP_COPY_T2B, RecCopyT2B);
    if (!r) {
        return;
    }
    target(&r->src, t, v);
    o2n_memcpy(&r->r, rg, sizeof(r->r));
    r->flags = (uint32_t)flags;
    r->reserved = 0;
    r->dst = dst;
    r->row = c->copy_row;
    r->image = c->copy_image;
}

static void put2(O2nNvnCmd *c, uint32_t op, uint32_t a, uint32_t b, uint32_t d)
{
    RecWords *r = o2n_nvn_cmd_put(c, op, 8 + 12);
    if (r) {
        r->n = 3;
        r->words[0] = a;
        r->words[1] = b;
        r->words[2] = d;
    }
}

static void nvnCommandBufferSetPrimitiveRestart(O2nNvnCmd *c, uint32_t en, int idx)
{
    put2(c, OP_PRIM_RESTART, en, (uint32_t)idx, 0);
}

static void nvnCommandBufferSetPatchSize(O2nNvnCmd *c, int n)
{
    put2(c, OP_PATCH_SIZE, (uint32_t)n, 0, 0);
}

static void nvnCommandBufferSetRasterizerDiscard(O2nNvnCmd *c, uint32_t en)
{
    put2(c, OP_RAST_DISCARD, en, 0, 0);
}

static void nvnCommandBufferSetDepthBounds(O2nNvnCmd *c, uint32_t en, float n, float f)
{
    union {
        float f;
        uint32_t u;
    } a = {n}, b = {f};
    put2(c, OP_DEPTH_BOUNDS, (en & 0xFFu) != 0, a.u, b.u); /* NVNboolean: low byte */
}

/* Tiled cache (binning) control: deko3d never turns the tiled cache on, so
   there is nothing to record. */
static void nvnCommandBufferSetTiledCacheAction(O2nNvnCmd *c, int action)
{
    (void)c;
    (void)action;
}

static void nvnCommandBufferSetTiledCacheTileSize(O2nNvnCmd *c, int w, int h)
{
    (void)c;
    (void)w;
    (void)h;
}

static void nvnCommandBufferSetPolygonOffsetClamp(O2nNvnCmd *c, float fa, float un, float cl)
{
    union {
        float f;
        uint32_t u;
    } a = {fa}, b = {un}, d = {cl};
    put2(c, OP_POLY_OFFSET, a.u, b.u, d.u);
}

/* OP_STENCIL: words = {what (0 mask, 1 ref, 2 value mask), face, value} */
static void nvnCommandBufferSetStencilMask(O2nNvnCmd *c, int face, int m)
{
    put2(c, OP_STENCIL, 0, (uint32_t)face, (uint32_t)m);
}

static void nvnCommandBufferSetStencilRef(O2nNvnCmd *c, int face, int v)
{
    put2(c, OP_STENCIL, 1, (uint32_t)face, (uint32_t)v);
}

static void nvnCommandBufferSetStencilValueMask(O2nNvnCmd *c, int face, int m)
{
    put2(c, OP_STENCIL, 2, (uint32_t)face, (uint32_t)m);
}

static void nvnCommandBufferReportCounter(O2nNvnCmd *c, int type, uint64_t addr)
{
    static bool noted;
    RecBuffer *r = PUT(c, OP_COUNTER, RecBuffer);
    if (r) {
        r->stage = (uint32_t)type;
        r->slot = 0;
        r->addr = game_buf_addr(addr, 16, "ReportCounter destination", &noted);
        r->size = 0;
    }
}

/* The same record with slot 1: reset the counter instead of reporting it. */
static void nvnCommandBufferResetCounter(O2nNvnCmd *c, int type)
{
    RecBuffer *r = PUT(c, OP_COUNTER, RecBuffer);
    if (r) {
        r->stage = (uint32_t)type;
        r->slot = 1;
        r->addr = 0;
        r->size = 0;
    }
}

static void unsupported(O2nNvnCmd *c, uint32_t what)
{
    put2(c, OP_UNSUPPORTED, what, 0, 0);
}


static void nvnCommandBufferBeginTransformFeedback(O2nNvnCmd *c, uint64_t a)
{
    (void)a;
    unsupported(c, U_XFB_BEGIN);
}

static void nvnCommandBufferEndTransformFeedback(O2nNvnCmd *c, uint64_t a)
{
    (void)a;
    unsupported(c, U_XFB_END);
}

static void nvnCommandBufferBindTransformFeedbackBuffer(O2nNvnCmd *c, int i, uint64_t a, size_t n)
{
    (void)i;
    (void)a;
    (void)n;
    unsupported(c, U_XFB_BIND);
}

static void nvnCommandBufferDrawTransformFeedback(O2nNvnCmd *c, int m, uint64_t a)
{
    (void)m;
    (void)a;
    unsupported(c, U_XFB_DRAW);
}

/* --- more command buffer commands -------------------------------------------------------- */

/* NVNbufferRange */
typedef struct {
    uint64_t addr, size;
} NvnBufferRange;

#define NB(x) (((uint32_t)(x) & 0xFFu) != 0)

static void nvnCommandBufferBindUniformBuffers(O2nNvnCmd *c, int st, int first, int n,
                                               const NvnBufferRange *r)
{
    for (int i = 0; r && i < n; i++) {
        put_buffer(c, OP_UBO, st, first + i, r[i].addr, (size_t)r[i].size);
    }
}

static void nvnCommandBufferBindStorageBuffers(O2nNvnCmd *c, int st, int first, int n,
                                               const NvnBufferRange *r)
{
    for (int i = 0; r && i < n; i++) {
        put_buffer(c, OP_SSBO, st, first + i, r[i].addr, (size_t)r[i].size);
    }
}

static void nvnCommandBufferBindVertexBuffers(O2nNvnCmd *c, int first, int n,
                                              const NvnBufferRange *r)
{
    for (int i = 0; r && i < n; i++) {
        put_buffer(c, OP_VBUF, 0, first + i, r[i].addr, (size_t)r[i].size);
    }
}

static void nvnCommandBufferBindTextures(O2nNvnCmd *c, int st, int first, int n, const uint64_t *h)
{
    for (int i = 0; h && i < n; i++) {
        put_handle(c, OP_TEXTURE, st, first + i, h[i]);
    }
}

/* NVN2 deferred binds and pushes: the arguments of the plain calls, but the
   handles, buffer ranges or constants are read at submit, not when they are
   recorded. The Switch 2 driver reads them in nvnQueueSubmitCommands, so a
   game may rewrite them right after a submit. Each record keeps the game's
   address (RecDefer) and the records of one call begin a piece, where
   defer_snapshot finds them. */
static void *put_defer(O2nNvnCmd *c, uint32_t op, size_t payload, size_t at, size_t n,
                       const void *src)
{
    __atomic_store_n(&g_defer_used, true, __ATOMIC_RELAXED);
    RecDefer *d = o2n_nvn_cmd_put(c, OP_DEFER, (uint32_t)(sizeof(RecDefer) + payload));
    if (!d) {
        return NULL;
    }
    d->op = op;
    d->at = (uint16_t)at;
    d->n = (uint16_t)n;
    d->src = (uint64_t)(uintptr_t)src;
    o2n_memset(d + 1, 0, payload);
    return d + 1;
}

static void bind_handles_deferred(O2nNvnCmd *c, uint32_t op, int st, int first, int n,
                                  const uint64_t *h)
{
    o2n_nvn_cmd_split(c);
    for (int i = 0; h && i < n; i++) {
        RecHandle *r = put_defer(c, op, sizeof(RecHandle), 8, 8, &h[i]);
        if (!r) {
            return;
        }
        r->stage = (uint32_t)st;
        r->slot = (uint32_t)(first + i);
    }
}

static void bind_buffers_deferred(O2nNvnCmd *c, uint32_t op, int st, int first, int n,
                                  const NvnBufferRange *b)
{
    o2n_nvn_cmd_split(c);
    for (int i = 0; b && i < n; i++) {
        RecBuffer *r = put_defer(c, op, sizeof(RecBuffer), 8, 16, &b[i]); /* addr, size */
        if (!r) {
            return;
        }
        r->stage = (uint32_t)st;
        r->slot = (uint32_t)(first + i);
    }
}

static void nvnCommandBufferBindTexturesDeferred(O2nNvnCmd *c, int st, int first, int n,
                                                 const uint64_t *h)
{
    bind_handles_deferred(c, OP_TEXTURE, st, first, n, h);
}

static void nvnCommandBufferBindImagesDeferred(O2nNvnCmd *c, int st, int first, int n,
                                               const uint64_t *h)
{
    bind_handles_deferred(c, OP_IMAGE, st, first, n, h);
}

static void nvnCommandBufferBindSeparateTexturesDeferred(O2nNvnCmd *c, int st, int first, int n,
                                                         const uint64_t *h)
{
    bind_handles_deferred(c, OP_SEP_TEXTURE, st, first, n, h);
}

static void nvnCommandBufferBindSeparateSamplersDeferred(O2nNvnCmd *c, int st, int first, int n,
                                                         const uint64_t *h)
{
    bind_handles_deferred(c, OP_SEP_SAMPLER, st, first, n, h);
}

static void nvnCommandBufferBindUniformBuffersDeferred(O2nNvnCmd *c, int st, int first, int n,
                                                       const NvnBufferRange *b)
{
    bind_buffers_deferred(c, OP_UBO, st, first, n, b);
}

static void nvnCommandBufferBindStorageBuffersDeferred(O2nNvnCmd *c, int st, int first, int n,
                                                       const NvnBufferRange *b)
{
    bind_buffers_deferred(c, OP_SSBO, st, first, n, b);
}

/* At submit, on the game's thread: the game's values as they are now. Only
   the first records of each piece are read. */
static void defer_snapshot(uint64_t handle)
{
    static bool noted[2];
    const uint64_t *e = (const uint64_t *)(uintptr_t)handle;
    for (uint32_t steps = 0; e && !((uintptr_t)e & 7) && steps < O2N_NVN_WALK_MAX_ENTRIES;
         steps++) {
        uint64_t v = *e;
        uint8_t *p = (uint8_t *)(uintptr_t)((v & O2N_NVN_CTL_ADDR_MASK) << 3);
        if (v >> 62 == O2N_NVN_CTL_LINK) {
            e = (const uint64_t *)p;
            continue;
        }
        if (v >> 62 != O2N_NVN_CTL_PIECE) {
            return; /* the end */
        }
        const uint8_t *end = p + (((v >> 44) & O2N_NVN_CTL_LEN_MASK) << 3);
        while (p + 8 + sizeof(RecDefer) <= end) {
            const uint32_t *rh = (const uint32_t *)p;
            RecDefer *d = (RecDefer *)(p + 8);
            if (rh[0] != OP_DEFER || rh[1] > (size_t)(end - p) ||
                rh[1] < 8 + sizeof(RecDefer) + d->at + d->n) {
                break;
            }
            uint8_t *pl = (uint8_t *)(d + 1);
            o2n_memcpy(pl + d->at, (const void *)(uintptr_t)d->src, d->n);
            if (d->op == OP_UBO || d->op == OP_SSBO) {
                RecBuffer *b = (RecBuffer *)pl;
                uint32_t k = d->op == OP_SSBO;
                b->addr = game_buf_addr(b->addr, b->size,
                                        k ? "deferred storage buffer bind"
                                          : "deferred uniform buffer bind",
                                        &noted[k]);
            }
            p += rh[1];
        }
        e++;
    }
}

static void nvnCommandBufferBindImages(O2nNvnCmd *c, int st, int first, int n, const uint64_t *h)
{
    for (int i = 0; h && i < n; i++) {
        put_handle(c, OP_IMAGE, st, first + i, h[i]);
    }
}

static void nvnCommandBufferBindTransformFeedbackBuffers(O2nNvnCmd *c, int first, int n,
                                                         const NvnBufferRange *r)
{
    (void)first;
    (void)n;
    (void)r;
    unsupported(c, U_XFB_BIND);
}

static void nvnCommandBufferPauseTransformFeedback(O2nNvnCmd *c, uint64_t a)
{
    (void)a;
    unsupported(c, U_XFB_PAUSE);
}

static void nvnCommandBufferResumeTransformFeedback(O2nNvnCmd *c, uint64_t a)
{
    (void)a;
    unsupported(c, U_XFB_RESUME);
}

/* Separate textures and samplers: the replay keeps them as the driver keeps
   them, in its bank 2 tables (nvn_dk.c c2_word), and makes a shader's
   handles from those where the shader pairs them. */
static void nvnCommandBufferBindSeparateTexture(O2nNvnCmd *c, int st, int i, uint64_t h)
{
    put_handle(c, OP_SEP_TEXTURE, st, i, h);
}

static void nvnCommandBufferBindSeparateSampler(O2nNvnCmd *c, int st, int i, uint64_t h)
{
    put_handle(c, OP_SEP_SAMPLER, st, i, h);
}

static void nvnCommandBufferBindSeparateTextures(O2nNvnCmd *c, int st, int first, int n,
                                                 const uint64_t *h)
{
    for (int i = 0; h && i < n; i++) {
        put_handle(c, OP_SEP_TEXTURE, st, first + i, h[i]);
    }
}

static void nvnCommandBufferBindSeparateSamplers(O2nNvnCmd *c, int st, int first, int n,
                                                 const uint64_t *h)
{
    for (int i = 0; h && i < n; i++) {
        put_handle(c, OP_SEP_SAMPLER, st, first + i, h[i]);
    }
}

static void nvnCommandBufferDrawTexture(O2nNvnCmd *c, uint64_t h, const float *dst,
                                        const float *src)
{
    (void)h;
    (void)dst;
    (void)src;
    unsupported(c, U_DRAW_TEXTURE);
}

static void nvnCommandBufferSetProgramSubroutines(O2nNvnCmd *c, const NvnProg *p, int st,
                                                  int first, int n, const int *v)
{
    (void)p;
    (void)st;
    (void)first;
    (void)n;
    (void)v;
    unsupported(c, U_SUBROUTINES);
}

/* An OP_STATE record: kind, then n words. */
static void put_state(O2nNvnCmd *c, uint32_t kind, int n, const void *v)
{
    if (n < 0 || n > 31) {
        return;
    }
    RecWords *r = o2n_nvn_cmd_put(c, OP_STATE, 8 + 4 + (uint32_t)n * 4);
    if (!r) {
        return;
    }
    r->n = (uint32_t)n + 1;
    r->reserved = 0;
    r->words[0] = kind;
    if (n) {
        o2n_memcpy(&r->words[1], v, (size_t)n * 4);
    }
}

static void put_state1(O2nNvnCmd *c, uint32_t kind, uint32_t v)
{
    put_state(c, kind, 1, &v);
}

static void put_statef(O2nNvnCmd *c, uint32_t kind, float f)
{
    put_state(c, kind, 1, &f);
}

static void nvnCommandBufferSetAlphaRef(O2nNvnCmd *c, float ref)
{
    put_statef(c, ST_ALPHA_REF, ref);
}

static void nvnCommandBufferSetBlendColor(O2nNvnCmd *c, const float *rgba)
{
    if (rgba) {
        put_state(c, ST_BLEND_COLOR, 4, rgba);
    }
}

static void nvnCommandBufferSetLineWidth(O2nNvnCmd *c, float w)
{
    put_statef(c, ST_LINE_WIDTH, w);
}

static void nvnCommandBufferSetPointSize(O2nNvnCmd *c, float s)
{
    put_statef(c, ST_POINT_SIZE, s);
}

static void nvnCommandBufferSetSampleMask(O2nNvnCmd *c, int m)
{
    put_state1(c, ST_SAMPLE_MASK, (uint32_t)m);
}

static void nvnCommandBufferSetConservativeRasterEnable(O2nNvnCmd *c, uint32_t e)
{
    put_state1(c, ST_CONSERVATIVE, NB(e));
}

static void nvnCommandBufferSetConservativeRasterDilate(O2nNvnCmd *c, float d)
{
    put_statef(c, ST_DILATE, d);
}

static void nvnCommandBufferSetSubpixelPrecisionBias(O2nNvnCmd *c, int x, int y)
{
    uint32_t v[2] = {(uint32_t)x, (uint32_t)y};
    put_state(c, ST_SUBPIXEL_BIAS, 2, v);
}

static void nvnCommandBufferSetDepthClamp(O2nNvnCmd *c, uint32_t e)
{
    put_state1(c, ST_DEPTH_CLAMP, NB(e));
}

/* NVN2: which vertex of a primitive gives its flat-shaded values, 0 the
   first, 1 the last. The console's driver writes the mode into the 3D class's
   SET_PROVOKING_VERTEX (method 0x1684; nxnative), the same encoding as
   deko3d's DkProvokingVertex, which keeps it in the rasterizer state
   (nvn_dk.c rast_bind). */
static void nvnCommandBufferSetProvokingVertexMode(O2nNvnCmd *c, int mode)
{
    NOTE_ONCE("NVN: SetProvokingVertexMode %d (the %s vertex) first set", mode,
              mode ? "last" : "first");
    put_state1(c, ST_PROVOKING, mode != 0);
}

static void nvnCommandBufferSetOuterTessellationLevels(O2nNvnCmd *c, const float *l)
{
    if (l) {
        put_state(c, ST_TESS_OUTER, 4, l);
    }
}

static void nvnCommandBufferSetInnerTessellationLevels(O2nNvnCmd *c, const float *l)
{
    if (l) {
        put_state(c, ST_TESS_INNER, 2, l);
    }
}

static void nvnCommandBufferBindCoverageModulationTable(O2nNvnCmd *c, const float *t)
{
    if (t) {
        put_state(c, ST_COVERAGE_TABLE, 16, t);
    }
}

/* NVNviewportSwizzle: x, y, z, w per viewport, the values deko3d's. */
static void nvnCommandBufferSetViewportSwizzles(O2nNvnCmd *c, int first, int n, const int *sw)
{
    if (first < 0 || n <= 0 || first + n > 16 || !sw) {
        return;
    }
    uint32_t v[2 + 16];
    v[0] = (uint32_t)first;
    v[1] = (uint32_t)n;
    for (int i = 0; i < n; i++) {
        v[2 + i] = (uint32_t)(sw[4 * i] & 7) | (uint32_t)(sw[4 * i + 1] & 7) << 8 |
                   (uint32_t)(sw[4 * i + 2] & 7) << 16 | (uint32_t)(sw[4 * i + 3] & 7) << 24;
    }
    put_state(c, ST_VIEWPORT_SWIZZLE, 2 + n, v);
}

static void nvnCommandBufferSetRenderEnable(O2nNvnCmd *c, uint32_t e)
{
    put_state1(c, ST_RENDER_ENABLE, NB(e));
}

/* Draws while the 64-bit values at a and a + 16 (two counter reports) are
   equal (mode 0) or not equal (mode 1): the 3D engine's render condition
   (nvn_dk.c ST_RENDER_COND). The Switch 1 driver writes the same: address
   and mode 3 or 4 at method 0x554, nothing for other modes. SetRenderEnable
   takes it off. */
static void nvnCommandBufferSetRenderEnableConditional(O2nNvnCmd *c, int mode, uint64_t a)
{
    static bool noted;
    uint64_t g = game_buf_addr(a, 32, "conditional render's counters", &noted);
    if (!g || (mode != 0 && mode != 1)) {
        unsupported(c, U_CONDITIONAL);
        return;
    }
    NOTE_ONCE("NVN: SetRenderEnableConditional first set: mode %d (draw while the counters "
              "are %s), counters at 0x%lx, GPU 0x%lx",
              mode, mode ? "not equal" : "equal", (unsigned long)a, (unsigned long)g);
    uint32_t v[3] = {(uint32_t)mode, (uint32_t)g, (uint32_t)(g >> 32)};
    put_state(c, ST_RENDER_COND, 3, v);
}

/* NVN2 (no prototypes known; modelled on SetRenderEnable and its
   conditional form). */
static void nvnCommandBufferSetComputeEnable(O2nNvnCmd *c, uint32_t e)
{
    put_state1(c, ST_COMPUTE_ENABLE, NB(e));
}

static void nvnCommandBufferSetCopyEnable(O2nNvnCmd *c, uint32_t e)
{
    put_state1(c, ST_COPY_ENABLE, NB(e));
}

static void nvnCommandBufferSetComputeEnableConditional(O2nNvnCmd *c, int mode, uint64_t a)
{
    (void)mode;
    (void)a;
    unsupported(c, U_CONDITIONAL);
}

static void nvnCommandBufferSetCopyEnableConditional(O2nNvnCmd *c, int mode, uint64_t a)
{
    (void)mode;
    (void)a;
    unsupported(c, U_CONDITIONAL);
}

static void nvnCommandBufferDiscardColor(O2nNvnCmd *c, int i)
{
    put_state1(c, ST_DISCARD_COLOR, (uint32_t)i);
}

static void nvnCommandBufferDiscardDepthStencil(O2nNvnCmd *c)
{
    put_state(c, ST_DISCARD_DS, 0, NULL);
}

static void nvnCommandBufferResolveDepthBuffer(O2nNvnCmd *c)
{
    put_state(c, ST_RESOLVE_DEPTH, 0, NULL);
}

/* The clear value goes to the GPU as raw words, read by the target's format:
   ClearColor's floats and these integers take the same record. */
static void nvnCommandBufferClearColori(O2nNvnCmd *c, int index, const int *rgba, int mask)
{
    if (rgba) {
        nvnCommandBufferClearColor(c, index, (const float *)rgba, mask);
    }
}

static void nvnCommandBufferClearColorui(O2nNvnCmd *c, int index, const uint32_t *rgba, int mask)
{
    if (rgba) {
        nvnCommandBufferClearColor(c, index, (const float *)rgba, mask);
    }
}

static void clear_tex(O2nNvnCmd *c, const NvnTex *t, const NvnView *v, const NvnCopyRegion *rg,
                      const void *rgba, int mask)
{
    if (!rg || !rgba) {
        return;
    }
    tex_gpu_written(t, "a texture clear");
    RecClearTex *r = PUT(c, OP_CLEAR_TEX, RecClearTex);
    if (!r) {
        return;
    }
    target(&r->dst, t, v);
    o2n_memcpy(&r->r, rg, sizeof(r->r));
    r->mask = (uint32_t)mask;
    r->reserved = 0;
    o2n_memcpy(r->rgba, rgba, 16);
}

static void nvnCommandBufferClearTexture(O2nNvnCmd *c, const NvnTex *t, const NvnView *v,
                                         const NvnCopyRegion *rg, const float *rgba, int mask)
{
    clear_tex(c, t, v, rg, rgba, mask);
}

static void nvnCommandBufferClearTexturei(O2nNvnCmd *c, const NvnTex *t, const NvnView *v,
                                          const NvnCopyRegion *rg, const int *rgba, int mask)
{
    clear_tex(c, t, v, rg, rgba, mask);
}

static void nvnCommandBufferClearTextureui(O2nNvnCmd *c, const NvnTex *t, const NvnView *v,
                                           const NvnCopyRegion *rg, const uint32_t *rgba, int mask)
{
    clear_tex(c, t, v, rg, rgba, mask);
}

static void nvnCommandBufferClearBuffer(O2nNvnCmd *c, uint64_t dst, size_t n, uint32_t value)
{
    static bool noted;
    dst = game_buf_addr(dst, n, "ClearBuffer destination", &noted);
    watch_copied(dst, n);
    tiled_copied(dst, n);
    RecClearBuf *r = PUT(c, OP_CLEAR_BUF, RecClearBuf);
    if (r) {
        r->dst = dst;
        r->size = n;
        r->value = value;
        r->reserved = 0;
    }
}

static void nvnCommandBufferDispatchComputeIndirect(O2nNvnCmd *c, uint64_t a)
{
    static bool noted;
    RecBuffer *r = PUT(c, OP_DISPATCH_INDIRECT, RecBuffer);
    if (r) {
        r->stage = NVN_STAGE_COMPUTE;
        r->slot = 0;
        r->addr = game_buf_addr(a, 12, "indirect dispatch's arguments", &noted);
        r->size = 12;
    }
}

static void nvnCommandBufferReportValue(O2nNvnCmd *c, uint32_t value, uint64_t a)
{
    static bool noted;
    RecBuffer *r = PUT(c, OP_REPORT_VALUE, RecBuffer);
    if (r) {
        r->stage = 0;
        r->slot = value;
        r->addr = game_buf_addr(a, 4, "ReportValue destination", &noted);
        r->size = 4;
    }
}

/* Inline update of a uniform buffer, ordered with the draws around it. A
   large update is split into records the recorder can hold. */
static void nvnCommandBufferUpdateUniformBuffer(O2nNvnCmd *c, uint64_t ubo, size_t ubo_size,
                                                int64_t off, size_t n, const void *data)
{
    if (!data || off < 0 || ubo_size > 0x10000 || (uint64_t)off + n > ubo_size) {
        ONCE("NVN: a uniform buffer update outside its buffer (offset 0x%lx, 0x%lx bytes, "
             "buffer 0x%lx); skipped",
             (unsigned long)off, (unsigned long)n, (unsigned long)ubo_size);
        return;
    }
    static bool noted;
    ubo = game_buf_addr(ubo, ubo_size, "UpdateUniformBuffer's buffer", &noted);
    const uint8_t *d = data;
    const size_t chunk = 0x7000; /* deko3d pushes at most 0x7FFC bytes at a time */
    for (size_t done = 0; done < n; done += chunk) {
        size_t k = n - done < chunk ? n - done : chunk;
        RecUpdateUbo *r = o2n_nvn_cmd_put(c, OP_UPDATE_UBO, sizeof(RecUpdateUbo) + (uint32_t)k);
        if (!r) {
            return;
        }
        r->ubo = ubo;
        r->ubo_size = (uint32_t)ubo_size;
        r->off = (uint32_t)((uint64_t)off + done);
        r->size = (uint32_t)k;
        r->reserved = 0;
        o2n_memcpy(r->data, d + done, k);
    }
}

static void resolve(O2nNvnCmd *c, const NvnTex *s, const NvnView *sv, const NvnTex *d,
                    const NvnView *dv)
{
    tex_gpu_written(d, "a multisample resolve");
    RecResolve *r = PUT(c, OP_RESOLVE, RecResolve);
    if (r) {
        target(&r->src, s, sv);
        target(&r->dst, d, dv);
    }
}

static void nvnCommandBufferDownsample(O2nNvnCmd *c, const NvnTex *s, const NvnTex *d)
{
    resolve(c, s, NULL, d, NULL);
}

static void nvnCommandBufferDownsampleTextureView(O2nNvnCmd *c, const NvnTex *s, const NvnView *sv,
                                                  const NvnTex *d, const NvnView *dv)
{
    resolve(c, s, sv, d, dv);
}

/* The tiled variants resolve inside the tiled cache on the console; here
   the same resolve, after the pass. */
static void nvnCommandBufferTiledDownsample(O2nNvnCmd *c, const NvnTex *s, const NvnTex *d)
{
    resolve(c, s, NULL, d, NULL);
}

static void nvnCommandBufferTiledDownsampleTextureView(O2nNvnCmd *c, const NvnTex *s,
                                                       const NvnView *sv, const NvnTex *d,
                                                       const NvnView *dv)
{
    resolve(c, s, sv, d, dv);
}

static void multi_draw(O2nNvnCmd *c, int pr, uint32_t type, uint64_t ib, uint64_t ind,
                       uint64_t count, int max, int64_t stride)
{
    static bool noted[3];
    RecMultiDraw *r = PUT(c, OP_MULTI_DRAW_COUNT, RecMultiDraw);
    if (r) {
        r->prim = (uint32_t)pr;
        r->type = type;
        /* type ~0: no index buffer (arrays); the index bytes from the first
           256 draws' arguments otherwise. */
        uint32_t nd = max > 0 ? (max < 256 ? (uint32_t)max : 256u) : 1u;
        r->ib = game_idx_addr(ib,
                              type == ~0u ? 1
                                          : ind_idx_bytes(ib, ind, (int)type, nd,
                                                          stride > 0 ? (uint64_t)stride : 20),
                              "multi-draw's index buffer", &noted[0]);
        r->indirect = game_buf_addr(ind, 16, "multi-draw's arguments", &noted[1]);
        r->count = game_buf_addr(count, 4, "multi-draw's count", &noted[2]);
        r->max = max > 0 ? (uint32_t)max : 0;
        r->stride = stride > 0 ? (uint32_t)stride : 0;
    }
}

static void nvnCommandBufferMultiDrawArraysIndirectCount(O2nNvnCmd *c, int pr, uint64_t ind,
                                                         uint64_t count, int max, int64_t stride)
{
    multi_draw(c, pr, ~0u, 0, ind, count, max, stride);
}

static void nvnCommandBufferMultiDrawElementsIndirectCount(O2nNvnCmd *c, int pr, int it,
                                                           uint64_t ib, uint64_t ind,
                                                           uint64_t count, int max, int64_t stride)
{
    multi_draw(c, pr, (uint32_t)it, ib, ind, count, max, stride);
}

/* NVNevent: a 32-bit value in a pool, signalled and waited for by the GPU
   (semaphores) or the CPU. */
static uint64_t event_gpu(const NvnEvent *e)
{
    if (!e || e->magic != NVN_EVENT_MAGIC) {
        ONCE("NVN: a GPU signal or wait on an uninitialized event; skipped");
        return 0;
    }
    uint64_t a = data_addr(e->pool, e->off, 4, false);
    if (!a) {
        ONCE("NVN: an event's memory has no GPU address; its signals and waits are skipped");
    }
    return a;
}

/* Event waits keep the game's mode: an exact value (mode 0) is waited for
   exactly, as the Switch 2 driver does (GPFIFO acquire 0x1001). A game may
   reset its events to 0xFFFFFFFF each frame and then signal counter values
   0, 1, 2 ... from one queue to another; a wait for a value or later would
   pass on the previous frame's values. */
static void nvnCommandBufferSignalEvent(O2nNvnCmd *c, const NvnEvent *e, int mode, int loc,
                                        int flags, uint32_t value)
{
    (void)flags;
    uint64_t a = event_gpu(e);
    if (!a) {
        return;
    }
    RecEvent *r = PUT(c, OP_EVENT, RecEvent);
    if (r) {
        *r = (RecEvent){a, 0, (uint32_t)mode, (uint32_t)loc, value};
    }
}

static void nvnCommandBufferWaitEvent(O2nNvnCmd *c, const NvnEvent *e, int mode, uint32_t value)
{
    uint64_t a = event_gpu(e);
    if (!a) {
        return;
    }
    RecEvent *r = PUT(c, OP_EVENT, RecEvent);
    if (r) {
        *r = (RecEvent){a, 1, (uint32_t)mode, 0, value};
    }
}

static void nvnCommandBufferCallCommands(O2nNvnCmd *c, int n, const uint64_t *h)
{
    for (int i = 0; h && i < n; i++) {
        if (!o2n_nvn_cmd_call(c, h[i])) {
            ONCE("NVN: CallCommands: handle 0x%lx could not be called (a bad list or no control "
                 "memory)",
                 (unsigned long)h[i]);
        }
    }
}

static void nvnCommandBufferCopyCommands(O2nNvnCmd *c, int n, const uint64_t *h)
{
    for (int i = 0; h && i < n; i++) {
        if (!o2n_nvn_cmd_copy(c, h[i], OP_DEFER)) {
            ONCE("NVN: CopyCommands: handle 0x%lx could not be copied (a bad list or no command "
                 "memory)",
                 (unsigned long)h[i]);
        }
    }
}

static size_t nvnCommandBufferGetCommandMemorySize(const O2nNvnCmd *c)
{
    return (size_t)c->cmd_size;
}

static size_t nvnCommandBufferGetControlMemorySize(const O2nNvnCmd *c)
{
    return (size_t)c->ctl_size;
}

static size_t nvnCommandBufferGetCommandMemoryFree(const O2nNvnCmd *c)
{
    return o2n_nvn_cmd_command_free(c);
}

static size_t nvnCommandBufferGetControlMemoryFree(const O2nNvnCmd *c)
{
    return o2n_nvn_cmd_control_free(c);
}

static int64_t nvnCommandBufferGetCopyRowStride(const O2nNvnCmd *c)
{
    return c->copy_row;
}

static int64_t nvnCommandBufferGetCopyImageStride(const O2nNvnCmd *c)
{
    return c->copy_image;
}

static O2nNvnMemCb nvnCommandBufferGetMemoryCallback(const O2nNvnCmd *c)
{
    return c->cb;
}

static void *nvnCommandBufferGetMemoryCallbackData(const O2nNvnCmd *c)
{
    return c->cb_data;
}

static bool nvnCommandBufferIsRecording(const O2nNvnCmd *c)
{
    return c->recording != 0;
}

/* NVN2 (no prototypes known): the recorder always calls the memory
   callback when memory runs out, as without these. */
static void nvnCommandBufferSetCommandMemoryCallbackEnabled(O2nNvnCmd *c, uint32_t e)
{
    (void)c;
    if (!NB(e)) {
        NOTE_ONCE("NVN: the command memory callback was turned off; the recorder still calls it");
    }
}

static void nvnCommandBufferSetControlMemoryCallbackEnabled(O2nNvnCmd *c, uint32_t e)
{
    (void)c;
    if (!NB(e)) {
        NOTE_ONCE("NVN: the control memory callback was turned off; the recorder still calls it");
    }
}

/* --- more device, queue, memory pool and event calls ---------------------------------------- */

static uint64_t nvnDeviceGetTexelFetchHandle(const NvnDev *d, int id)
{
    (void)d;
    return (uint64_t)(uint32_t)id;
}

/* The two halves of a combined handle (nvnDeviceGetTextureHandle). */
static uint64_t nvnDeviceGetSeparateTextureHandle(const NvnDev *d, int id)
{
    (void)d;
    return (uint64_t)(uint32_t)id;
}

static uint64_t nvnDeviceGetSeparateSamplerHandle(const NvnDev *d, int id)
{
    (void)d;
    return (uint64_t)(uint32_t)id << 20;
}

/* The CPU's clock (the GPU's timer is not readable here; the two need not
   start together). */
static uint64_t nvnDeviceGetCurrentTimestampInNanoseconds(const NvnDev *d)
{
    (void)d;
    return armTicksToNs(armGetSystemTick());
}

/* NVNcounterData: counter, then timestamp. With gpu_timestamps ns a report
   is converted in place once its submit is done; raw ones are converted
   here (614.4 ticks a microsecond). */
static uint64_t nvnDeviceGetTimestampInNanoseconds(const NvnDev *d, const uint64_t *data)
{
    (void)d;
    if (!data) {
        return 0;
    }
    uint64_t t = data[1];
    return o2n_nvn_ts_mode() == O2N_TS_RAW ? t / 384 * 625 + t % 384 * 625 / 384 : t;
}

static void nvnDeviceInstallDebugCallback(NvnDev *d, void *cb, void *user, uint32_t enable)
{
    (void)d;
    (void)cb;
    (void)user;
    (void)enable;
    NOTE_ONCE("NVN: a debug callback was installed; there is no debug layer here, so it is never "
              "called");
}

static int nvnDeviceGenerateDebugDomainId(const NvnDev *d, const char *name)
{
    (void)d;
    (void)name;
    static int next;
    return __atomic_add_fetch(&next, 1, __ATOMIC_RELAXED);
}

static bool nvnDeviceIsExternalDebuggerAttached(const NvnDev *d)
{
    (void)d;
    return false;
}

static void nvnDeviceSetIntermediateShaderCache(NvnDev *d, int n)
{
    (void)d;
    (void)n;
}

static void nvnDeviceWalkDebugDatabase(const NvnDev *d, int type, void *cb, void *user)
{
    (void)d;
    (void)type;
    (void)cb;
    (void)user;
    NOTE_ONCE("NVN: WalkDebugDatabase: there is no debug database here; the callback is not "
              "called");
}

/* No zero-bandwidth clear table here: nothing is registered, clears with
   any value still work. */
static bool fast_clear_none(void)
{
    NOTE_ONCE("NVN: fast clear values are not registered on the Switch 1 backend (clears with "
              "any value still work)");
    return false;
}

static bool nvnDeviceRegisterFastClearColor(NvnDev *d, const float *c, int f)
{
    (void)d;
    (void)c;
    (void)f;
    return fast_clear_none();
}

static bool nvnDeviceRegisterFastClearColori(NvnDev *d, const int *c, int f)
{
    (void)d;
    (void)c;
    (void)f;
    return fast_clear_none();
}

static bool nvnDeviceRegisterFastClearColorui(NvnDev *d, const uint32_t *c, int f)
{
    (void)d;
    (void)c;
    (void)f;
    return fast_clear_none();
}

static bool nvnDeviceRegisterFastClearDepth(NvnDev *d, float z)
{
    (void)d;
    (void)z;
    return fast_clear_none();
}

static bool nvnDeviceRegisterFastClearStencil(NvnDev *d, int s)
{
    (void)d;
    (void)s;
    return fast_clear_none();
}

/* NVNqueueGetErrorResult: 0 no error, 1 an unknown GPU error. The error
   info is not filled in (its layout is not known). */
static int nvnQueueGetError(NvnQueue *q, void *info)
{
    (void)info;
    if (!queue_slot(q)) {
        return 0;
    }
    return __atomic_load_n(&g_nvn.queues[q->slot - 1].in_error, __ATOMIC_ACQUIRE) ? 1 : 0;
}

static size_t queue_mem_used(void)
{
    NOTE_ONCE("NVN: queue memory use is not counted (the queues keep their own command rings); "
              "0 returned");
    return 0;
}

static size_t nvnQueueGetTotalCommandMemoryUsed(NvnQueue *q)
{
    (void)q;
    return queue_mem_used();
}

static size_t nvnQueueGetTotalComputeMemoryUsed(NvnQueue *q)
{
    (void)q;
    return queue_mem_used();
}

static size_t nvnQueueGetTotalControlMemoryUsed(NvnQueue *q)
{
    (void)q;
    return queue_mem_used();
}

static void nvnQueueResetMemoryUsageCounts(NvnQueue *q)
{
    (void)q;
}

/* Virtual pools: the GPU pages are mapped on the service thread
   (nvn_vpool.c). Requests go over in batches; the first refused one ends the
   call with false, the ones before it stay done. */
#define VMAP_BATCH 16
static bool nvnMemoryPoolMapVirtual(NvnPool *p, int n, const void *req)
{
    FIRST("nvnMemoryPoolMapVirtual");
    NvnPoolHost *h = pool_host(p);
    if (!h || !(p->flags & NVN_POOL_VIRTUAL) || n < 0 || (n && !req)) {
        ONCE("NVN: MapVirtual on pool %u (flags 0x%x, %d requests), which is no virtual memory "
             "pool; refused",
             p ? p->slot : 0, p ? p->flags : 0, n);
        return false;
    }
    const NvnMapRequest *r = req;
    NvnVmapReq q[VMAP_BATCH];
    for (int i = 0; i < n;) {
        uint32_t k = 0;
        for (; k < VMAP_BATCH && i < n; k++, i++) {
            const NvnPool *ph = r[i].phys;
            if (ph && !pool_host(ph)) {
                ONCE("NVN: MapVirtual request %d names no memory pool; refused", i);
                return false;
            }
            q[k].pslot = ph ? ph->slot : 0;
            q[k].storage_class = r[i].storage_class;
            q[k].poff = r[i].poff;
            q[k].voff = r[i].voff;
            q[k].size = r[i].size;
        }
        NvnCall c = {.op = NC_VMAP, .a = {p->slot, k}, .p = {q}};
        if (rpc(&c) != 0) {
            return false;
        }
    }
    return true;
}

static bool nvnEventInitialize(NvnEvent *e, const NvnEventBuilder *b)
{
    FIRST("nvnEventInitialize");
    o2n_memset(e, 0, sizeof(*e));
    if (!b || !b->pool || b->pool->magic != NVN_POOL_MAGIC || b->off < 0 || !b->pool->mem ||
        (uint64_t)b->off + 4 > b->pool->size) {
        ONCE("NVN: an event without valid storage; not initialized");
        return false;
    }
    e->magic = NVN_EVENT_MAGIC;
    e->pool = b->pool;
    e->off = b->off;
    return true;
}

static void nvnEventFinalize(NvnEvent *e)
{
    e->magic = 0;
}

static volatile uint32_t *event_cpu(const NvnEvent *e)
{
    if (!e || e->magic != NVN_EVENT_MAGIC) {
        return NULL;
    }
    return (volatile uint32_t *)(e->pool->mem + e->off);
}

static uint32_t nvnEventGetValue(const NvnEvent *e)
{
    volatile uint32_t *p = event_cpu(e);
    if (!p) {
        return 0;
    }
    cache_flush(e->pool, e->off, 4); /* lines cached before the GPU wrote */
    return __atomic_load_n(p, __ATOMIC_ACQUIRE);
}

/* NVNeventSignalMode: 0 write, 1 add. Earlier CPU writes are published
   first (release). */
static void nvnEventSignal(NvnEvent *e, int mode, uint32_t value)
{
    volatile uint32_t *p = event_cpu(e);
    if (!p) {
        return;
    }
    if (mode == 1) {
        __atomic_fetch_add(p, value, __ATOMIC_RELEASE);
    } else {
        __atomic_store_n(p, value, __ATOMIC_RELEASE);
    }
    cache_flush(e->pool, e->off, 4);
}

/* --- more texture calls ---------------------------------------------------------------- */

/* The bytes per block row and block rows of a region (the format's blocks). */
static bool region_rows(const NvnTex *t, const NvnView *v, const NvnCopyRegion *r, uint64_t *row,
                        uint32_t *rows, uint32_t *bh)
{
    uint32_t f = v && (v->set & NVN_VIEW_FORMAT) ? v->format : (t ? t->format : 0);
    const O2nNvnFormat *nf = o2n_nvn_format(f);
    uint32_t bw = 1, h = 1;
    uint32_t bpb = nf && nf->image ? o2n_dk_format_block(nf->image, &bw, &h) : 0;
    if (!bpb || !r || r->width <= 0 || r->height <= 0) {
        return false;
    }
    *row = ((uint64_t)r->width + bw - 1) / bw * bpb;
    *rows = (uint32_t)(((uint64_t)r->height + h - 1) / h);
    *bh = h;
    return true;
}

/* Strided texel access: the packed call when the strides are the packed
   ones, else one call per block row (each a copy of its own). */
static void texels_strided(const NvnTex *t, const NvnView *v, const NvnCopyRegion *r, uint8_t *data,
                           int64_t row_stride, int64_t img_stride, bool read)
{
    uint64_t prow;
    uint32_t rows, bh;
    if (!data || !region_rows(t, v, r, &prow, &rows, &bh)) {
        ONCE("NVN: a strided texel %s with a region or format it cannot size; skipped",
             read ? "read" : "write");
        return;
    }
    uint64_t rs = row_stride > 0 ? (uint64_t)row_stride : prow;
    uint64_t is = img_stride > 0 ? (uint64_t)img_stride : rs * rows;
    uint32_t depth = r->depth > 0 ? (uint32_t)r->depth : 1;
    if (rs == prow && (depth == 1 || is == prow * rows)) {
        if (read) {
            nvnTextureReadTexels(t, v, r, data);
        } else {
            nvnTextureWriteTexels(t, v, r, data);
        }
        return;
    }
    for (uint32_t z = 0; z < depth; z++) {
        for (uint32_t y = 0; y < rows; y++) {
            int32_t ty = r->y + (int32_t)(y * bh);
            int32_t th = r->height - (int32_t)(y * bh);
            NvnCopyRegion one = {r->x, ty, r->z + (int32_t)z, r->width,
                                 th < (int32_t)bh ? th : (int32_t)bh, 1};
            uint8_t *p = data + z * is + y * rs;
            if (read) {
                nvnTextureReadTexels(t, v, &one, p);
            } else {
                nvnTextureWriteTexels(t, v, &one, p);
            }
        }
    }
}

static void nvnTextureReadTexelsStrided(const NvnTex *t, const NvnView *v, const NvnCopyRegion *r,
                                        void *out, int64_t row_stride, int64_t img_stride)
{
    texels_strided(t, v, r, out, row_stride, img_stride, true);
}

static void nvnTextureWriteTexelsStrided(const NvnTex *t, const NvnView *v, const NvnCopyRegion *r,
                                         const void *src, int64_t row_stride, int64_t img_stride)
{
    texels_strided(t, v, r, (uint8_t *)(uintptr_t)src, row_stride, img_stride, false);
}

/* Byte offset of a view's first level and layer in the texture's storage
   (deko3d's layout): layers by the layer stride (the size over the layer
   count); levels by the size of the levels before it, as deko3d sizes them
   (exact for a level that starts a layout of its own; block heights that
   shrink between levels may not match). */
static int64_t view_offset(const NvnTex *t0, const NvnView *v)
{
    if (!v || !(v->set & (NVN_VIEW_LEVELS | NVN_VIEW_LAYERS))) {
        return 0;
    }
    ensure_device();
    NvnTex t = *t0;
    DkImageLayout l;
    if (!o2n_nvn_layout(&t, &l)) {
        return 0;
    }
    int64_t off = 0;
    uint32_t layers = t.target == NVN_TARGET_1D_ARRAY       ? (uint32_t)t.height
                      : t.target == NVN_TARGET_CUBEMAP       ? 6u
                      : t.target == NVN_TARGET_2D_ARRAY ||
                              t.target == NVN_TARGET_CUBEMAP_ARRAY ||
                              t.target == NVN_TARGET_2D_MULTISAMPLE_ARRAY
                          ? (uint32_t)t.depth
                          : 1u;
    if ((v->set & NVN_VIEW_LAYERS) && v->min_layer) {
        if (layers <= 1) {
            ONCE("NVN: a view offset for layer %u of a texture with no layers (target %u); "
                 "layer ignored",
                 v->min_layer, t.target);
        } else {
            off += (int64_t)(dkImageLayoutGetSize(&l) / layers) * v->min_layer;
        }
    }
    if ((v->set & NVN_VIEW_LEVELS) && v->base_level) {
        t.levels = v->base_level;
        if (layers > 1) {
            /* one layer's levels */
            if (t.target == NVN_TARGET_1D_ARRAY) {
                t.target = NVN_TARGET_1D;
                t.height = 1;
            } else {
                t.target = t.samples > 1 ? NVN_TARGET_2D_MULTISAMPLE : NVN_TARGET_2D;
                t.depth = 1;
            }
        }
        DkImageLayout lv;
        if (o2n_nvn_layout(&t, &lv)) {
            off += (int64_t)dkImageLayoutGetSize(&lv);
        }
    }
    return off;
}

static int64_t nvnTextureGetViewOffset(const NvnTex *t, const NvnView *v)
{
    return t && t->magic == NVN_TEX_MAGIC ? view_offset(t, v) : 0;
}

/* NVN2 (no prototype known; as nvnTextureGetViewOffset). */
static int64_t nvnTextureBuilderGetViewOffset(const NvnTexBuilder *b, const NvnView *v)
{
    NvnTex t;
    tex_from_builder(&t, b);
    return view_offset(&t, v);
}

/* --- more program and window calls ------------------------------------------------------- */

static bool nvnProgramSetSubroutineLinkage(NvnProg *p, int n, const void *maps)
{
    (void)p;
    (void)maps;
    ONCE("NVN: shader subroutine linkage (%d maps): the Switch 1 backend has no subroutines; "
         "failed",
         n);
    return false;
}

/* NVN2 program builders, modelled on nvnProgramSetShaders, whose shader data
   the builder keeps a pointer to until nvnProgramInitializeFromBuilder. The
   Switch 2 driver's builder keeps the device at +8, sample shading at +24,
   the shader count and array at +40 and +48 (the 16-byte NVNshaderData its
   nvnProgramSetShaders takes too), and debug data hashes (24-byte entries per
   stage, which it hands its shader setup as nvnProgramSetShadersExt's
   per-stage data; not applied here either), ray tracing modules and
   subroutine linkage after them. Games only use the calls, so this smaller
   layout fits in the game's builder. */
typedef struct {
    void *dev;
    const NvnShaderData *shaders;
    int32_t n;
    int32_t sample_shading;
} NvnProgBuilder;
_Static_assert(sizeof(NvnProgBuilder) <= 24, "NVNprogramBuilder");

static void nvnProgramBuilderSetDefaults(NvnProgBuilder *b)
{
    FIRST("nvnProgramBuilderSetDefaults (NVN2)");
    o2n_memset(b, 0, sizeof(*b));
}

static void nvnProgramBuilderSetDevice(NvnProgBuilder *b, void *d)
{
    b->dev = d;
}

static void *nvnProgramBuilderGetDevice(const NvnProgBuilder *b)
{
    return b->dev;
}

static void nvnProgramBuilderSetShaders(NvnProgBuilder *b, int n, const NvnShaderData *sd)
{
    b->shaders = sd;
    b->n = n;
}

static int nvnProgramBuilderGetShaderCount(const NvnProgBuilder *b)
{
    return b->n;
}

static const NvnShaderData *nvnProgramBuilderGetShaders(const NvnProgBuilder *b)
{
    return b->shaders;
}

static void nvnProgramBuilderSetSampleShading(NvnProgBuilder *b, int s)
{
    b->sample_shading = s;
}

static int nvnProgramBuilderGetSampleShading(const NvnProgBuilder *b)
{
    return b->sample_shading;
}

static bool nvnProgramInitializeFromBuilder(NvnProg *p, const NvnProgBuilder *b)
{
    FIRST("nvnProgramInitializeFromBuilder (NVN2)");
    if (!b || !nvnProgramInitialize(p, b->dev)) {
        return false;
    }
    if (b->n > 0 && b->shaders && !nvnProgramSetShaders(p, b->n, b->shaders)) {
        nvnProgramFinalize(p);
        return false;
    }
    return true;
}

/* NVN2: SetShaders with 24-byte elements (o2n/nvn_abi.h NvnShaderDataExt).
   The per-stage data behind ext is not known and not applied (logged once). */
static bool nvnProgramSetShadersExt(NvnProg *p, int n, const NvnShaderDataExt *se)
{
    FIRST("nvnProgramSetShadersExt");
    if (n < 0 || n > NVN_STAGES || (n && !se)) {
        O2N_ERR("NVN: nvnProgramSetShadersExt with %d stages", n);
        return false;
    }
    NvnShaderData sd[NVN_STAGES];
    for (int i = 0; i < n; i++) {
        sd[i] = se[i].sd;
        if (se[i].ext) {
            const uint64_t *x = se[i].ext;
            NOTE_ONCE("NVN: nvnProgramSetShadersExt: per-stage data 0x%016lx 0x%016lx 0x%016lx (stage "
                      "%d); its meaning is unknown and it is not applied",
                      (unsigned long)x[0], (unsigned long)x[1], (unsigned long)x[2], i);
        }
    }
    return nvnProgramSetShaders(p, n, sd);
}

static void nvnProgramSetSampleShading(NvnProg *p, int s)
{
    (void)p;
    if (s) {
        NOTE_ONCE("NVN: per-program sample shading %d asked for; not available here", s);
    }
}

/* NVN2 (no prototype known): the most scratch any loaded stage needs. */
static size_t nvnProgramGetScratchBytesPerWarp(const NvnProg *p)
{
    NvnProgHost *h = p && p->magic == NVN_PROG_MAGIC ? nvn_prog_host(p->slot) : NULL;
    if (!h || __atomic_load_n(&h->state, __ATOMIC_ACQUIRE) != 1) {
        return 0;
    }
    uint32_t m = 0;
    for (uint32_t i = 0; i < h->n && i < NVN_STAGES; i++) {
        if (h->sh[i] && h->sh[i]->scratch > m) {
            m = h->sh[i]->scratch;
        }
    }
    return m;
}

/* NVN2 (no prototype known): fewer textures in the acquire rotation. */
static void nvnWindowSetNumActiveTextures(NvnWin *w, int n)
{
    if (w->magic != NVN_WIN_MAGIC || n <= 0 || n > w->ntex) {
        return;
    }
    w->nactive = n; /* nvnWindowAcquireTexture rotates the first n */
}

/* --- NVN2's DLSS ----------------------------------------------------------------------------
 *
 * The Switch 1 GPU has no DLSS, and a Switch 2 title may evaluate a network
 * whatever nvnDeviceGetInteger says (even in its menus, with the capability
 * items answering unsupported). An evaluation here is a filtered, scaled copy
 * of the input colour's rectangle onto the output's (the 2D engine, as
 * nvnCommandBufferCopyTextureToTexture with NVN_COPY_LINEAR_FILTER), between
 * barriers that order it after the rendering of its input and before the
 * passes reading its output (the console's driver orders its own network).
 * Depth, motion vectors, jitter, the bias mask and the history are not used,
 * so the picture is softer than DLSS's. The layouts and argument orders are
 * nxnative's (dm/gfx/nvn/hle_nvn.c, "NVN2's DLSS"): the builder is packed in
 * the game's (0x108 bytes on its stack), the network in the memory the game
 * gives it (0x800 bytes), the parameters in the game's object.
 * GetOptimalSettings answers the method's input (0: half the output, 1: a
 * third, 2: the output) and the range of inputs, from a third of the output
 * to the output, smallest first (a game may evaluate only inside it). The
 * network's texture IDs and storage are the console driver's own needs and
 * are dropped. The capability items still say unsupported, so a title that
 * asks keeps its own upscaler. */
enum { DLSS_COLOR, DLSS_DEPTH, DLSS_MOTION, DLSS_OUTPUT, DLSS_BIAS, DLSS_EXPOSURE, DLSS_TEX };
typedef struct {
    int32_t w, h, method, preset;
    uint32_t flags;
} NvnDlssBuilder;
#define NVN_DLSS_MAGIC NVN_MAGIC('O', 'D', 'L', 'S')
typedef struct {
    NvnDlssBuilder b;
    uint32_t magic, serial, evals; /* evaluations recorded (diagnostics) */
} NvnDlssNet;
typedef struct {
    const NvnTex *tex[DLSS_TEX];
    int32_t iw, ih, base[DLSS_TEX][2];
    float mv[2], jitter[2], pre_exposure;
    uint32_t reset;
} NvnDlssParams;
_Static_assert(sizeof(NvnDlssBuilder) <= 0x108, "NVNdlssNetworkBuilder");
_Static_assert(sizeof(NvnDlssNet) <= 0x800, "NVNdlssNetwork");
_Static_assert(sizeof(NvnDlssParams) == 128, "NVNdlssParameters (nxnative's size)");

static int32_t dlss_factor(int32_t method)
{
    return method == 1 ? 3 : method == 2 ? 1 : 2;
}

static int32_t dlss_div(int32_t v, int32_t d)
{
    return v > 0 ? (v + d - 1) / d : 0;
}

static void nvnDlssNetworkBuilderSetDefaults(NvnDlssBuilder *b)
{
    o2n_memset(b, 0, sizeof(*b));
}

static void nvnDlssNetworkBuilderSetDevice(NvnDlssBuilder *b, const void *dev)
{
    (void)b;
    (void)dev;
}

static void nvnDlssNetworkBuilderSetOutputResolution(NvnDlssBuilder *b, int w, int h)
{
    b->w = w;
    b->h = h;
}

static void nvnDlssNetworkBuilderSetMethod(NvnDlssBuilder *b, int m)
{
    b->method = m;
}

static void nvnDlssNetworkBuilderSetPreset(NvnDlssBuilder *b, int p)
{
    b->preset = p;
}

static void nvnDlssNetworkBuilderSetFlags(NvnDlssBuilder *b, uint32_t f)
{
    b->flags = f;
}

static void nvnDlssNetworkBuilderSetMaxEvaluationEntries(NvnDlssBuilder *b, int n)
{
    (void)b;
    (void)n;
}

static void nvnDlssNetworkBuilderSetTextureIDs(NvnDlssBuilder *b, const void *pool, const int *ids,
                                               int n)
{
    (void)b;
    (void)pool;
    (void)ids;
    (void)n;
}

static void nvnDlssNetworkBuilderSetStorage(NvnDlssBuilder *b, void *mem, size_t n)
{
    (void)b;
    (void)mem;
    (void)n;
}

static size_t nvnDlssNetworkBuilderGetStorageSize(const NvnDlssBuilder *b)
{
    (void)b;
    return 0x1000; /* a page, for a game that allocates what it is told */
}

static bool nvnDlssNetworkBuilderGetOptimalSettings(const NvnDlssBuilder *b, int *ow, int *oh,
                                                    int *minw, int *minh, int *maxw, int *maxh,
                                                    float *sharp)
{
    int32_t f = dlss_factor(b->method);
    int32_t w = dlss_div(b->w, f), h = dlss_div(b->h, f);
    if (ow) {
        *ow = w;
    }
    if (oh) {
        *oh = h;
    }
    if (minw) {
        *minw = dlss_div(b->w, 3);
    }
    if (minh) {
        *minh = dlss_div(b->h, 3);
    }
    if (maxw) {
        *maxw = b->w;
    }
    if (maxh) {
        *maxh = b->h;
    }
    if (sharp) {
        *sharp = 0.0f;
    }
    /* The first few (the boot self-test asks once before the game). */
    static uint32_t told;
    if (__atomic_fetch_add(&told, 1, __ATOMIC_RELAXED) < 4) {
        O2N_INFO("NVN: DLSS optimal settings for a %dx%d network (method %d): input %dx%d, "
                 "%dx%d to %dx%d",
                 b->w, b->h, b->method, w, h, dlss_div(b->w, 3), dlss_div(b->h, 3), b->w, b->h);
    }
    return true;
}

static bool nvnDlssNetworkInitialize(NvnDlssNet *n, const NvnDlssBuilder *b)
{
    static uint32_t serial;
    n->b = *b;
    n->magic = NVN_DLSS_MAGIC;
    n->evals = 0;
    n->serial = __atomic_add_fetch(&serial, 1, __ATOMIC_RELAXED);
    if (n->serial <= 8) {
        O2N_INFO("NVN: DLSS network %u: %dx%d, method %d (input 1/%d), preset %d, flags 0x%x: a "
                 "filtered scaled copy stands in (no DLSS on the Switch 1 GPU)",
                 n->serial, b->w, b->h, b->method, dlss_factor(b->method), b->preset, b->flags);
    }
    return true;
}

static void nvnDlssNetworkFinalize(NvnDlssNet *n)
{
    if (n && n->magic == NVN_DLSS_MAGIC) {
        if (n->serial <= 16) {
            O2N_INFO("NVN: DLSS network %u finalized after %u evaluations recorded", n->serial,
                     __atomic_load_n(&n->evals, __ATOMIC_RELAXED));
        }
        n->magic = 0;
    }
}

static bool nvnDlssNetworkResize(NvnDlssNet *n, int w, int h)
{
    (void)n;
    NOTE_ONCE("NVN: DLSS network resized to %dx%d (each evaluation copies onto the network's "
              "output size)",
              w, h);
    return true;
}

static void nvnDlssParametersSetDefaults(NvnDlssParams *p)
{
    o2n_memset(p, 0, sizeof(*p));
    p->pre_exposure = 1.0f;
    p->mv[0] = p->mv[1] = 1.0f;
}

static void dlss_set_tex(NvnDlssParams *p, int k, const NvnTex *t, const NvnView *v)
{
    p->tex[k] = t;
    if (v) {
        NOTE_ONCE("NVN: a DLSS texture was given with a view; the whole texture is used");
    }
}

static void nvnDlssParametersSetInputColor(NvnDlssParams *p, const NvnTex *t, const NvnView *v)
{
    dlss_set_tex(p, DLSS_COLOR, t, v);
}

static void nvnDlssParametersSetDepth(NvnDlssParams *p, const NvnTex *t, const NvnView *v)
{
    dlss_set_tex(p, DLSS_DEPTH, t, v);
}

static void nvnDlssParametersSetMotionVectors(NvnDlssParams *p, const NvnTex *t, const NvnView *v)
{
    dlss_set_tex(p, DLSS_MOTION, t, v);
}

static void nvnDlssParametersSetOutputColor(NvnDlssParams *p, const NvnTex *t, const NvnView *v)
{
    dlss_set_tex(p, DLSS_OUTPUT, t, v);
}

static void nvnDlssParametersSetBiasCurrentColorMask(NvnDlssParams *p, const NvnTex *t,
                                                     const NvnView *v)
{
    dlss_set_tex(p, DLSS_BIAS, t, v);
}

static void nvnDlssParametersSetExposureTexture(NvnDlssParams *p, const NvnTex *t,
                                                const NvnView *v)
{
    dlss_set_tex(p, DLSS_EXPOSURE, t, v);
}

static void nvnDlssParametersSetInputSubrectangleSize(NvnDlssParams *p, int w, int h)
{
    p->iw = w;
    p->ih = h;
}

static void dlss_set_base(NvnDlssParams *p, int k, int x, int y)
{
    p->base[k][0] = x;
    p->base[k][1] = y;
}

static void nvnDlssParametersSetInputColorSubrectangleBase(NvnDlssParams *p, int x, int y)
{
    dlss_set_base(p, DLSS_COLOR, x, y);
}

static void nvnDlssParametersSetDepthSubrectangleBase(NvnDlssParams *p, int x, int y)
{
    dlss_set_base(p, DLSS_DEPTH, x, y);
}

static void nvnDlssParametersSetMotionVectorSubrectangleBase(NvnDlssParams *p, int x, int y)
{
    dlss_set_base(p, DLSS_MOTION, x, y);
}

static void nvnDlssParametersSetOutputSubrectangleBase(NvnDlssParams *p, int x, int y)
{
    dlss_set_base(p, DLSS_OUTPUT, x, y);
}

static void nvnDlssParametersSetBiasCurrentColorSubrectangleBase(NvnDlssParams *p, int x, int y)
{
    dlss_set_base(p, DLSS_BIAS, x, y);
}

static void nvnDlssParametersSetMotionVectorScale(NvnDlssParams *p, float x, float y)
{
    p->mv[0] = x;
    p->mv[1] = y;
}

static void nvnDlssParametersSetJitterOffset(NvnDlssParams *p, float x, float y)
{
    p->jitter[0] = x;
    p->jitter[1] = y;
}

static void nvnDlssParametersSetPreExposure(NvnDlssParams *p, float e)
{
    p->pre_exposure = e;
}

static void nvnDlssParametersSetHistoryReset(NvnDlssParams *p, uint32_t on)
{
    p->reset = on & 0xFFu; /* an NVNboolean: only its low 8 bits are the game's */
}

static void nvnDlssParametersSetEvaluationIndex(NvnDlssParams *p, int i)
{
    (void)p;
    (void)i;
}

/* One side of the copy: the rectangle at (x, y) of size w x h, cut to the
   texture's level 0. False if nothing is left. */
static bool dlss_rect(const NvnTex *t, int32_t x, int32_t y, int32_t w, int32_t h,
                      NvnCopyRegion *r)
{
    x = x < 0 ? 0 : x;
    y = y < 0 ? 0 : y;
    w = w > 0 ? w : t->width - x;
    h = h > 0 ? h : t->height - y;
    w = x + w > t->width ? t->width - x : w;
    h = y + h > t->height ? t->height - y : h;
    *r = (NvnCopyRegion){x, y, 0, w, h, 1};
    return w > 0 && h > 0;
}

static void nvnCommandBufferEvaluateDlss(O2nNvnCmd *c, NvnDlssNet *n, const NvnDlssParams *p)
{
    const NvnTex *in = p ? p->tex[DLSS_COLOR] : NULL, *out = p ? p->tex[DLSS_OUTPUT] : NULL;
    if (!n || n->magic != NVN_DLSS_MAGIC || !in || !out || in->magic != NVN_TEX_MAGIC ||
        out->magic != NVN_TEX_MAGIC) {
        ONCE("NVN: nvnCommandBufferEvaluateDlss without a network made here or without its "
             "input or output colour texture; skipped");
        return;
    }
    NvnCopyRegion sr, dr;
    int32_t ow = n->b.w, oh = n->b.h;
    /* A title that sizes the network's output as its input times a scale
       of its own truncates: one or two texels short of the texture's edge,
       the output still covers to it (928 * (1280 / 928) can come out as
       1279). */
    int32_t ox = p->base[DLSS_OUTPUT][0] > 0 ? p->base[DLSS_OUTPUT][0] : 0;
    int32_t oy = p->base[DLSS_OUTPUT][1] > 0 ? p->base[DLSS_OUTPUT][1] : 0;
    if (ow > 0 && out->width - ox - ow > 0 && out->width - ox - ow <= 2) {
        ow = out->width - ox;
    }
    if (oh > 0 && out->height - oy - oh > 0 && out->height - oy - oh <= 2) {
        oh = out->height - oy;
    }
    if (!dlss_rect(in, p->base[DLSS_COLOR][0], p->base[DLSS_COLOR][1], p->iw, p->ih, &sr) ||
        !dlss_rect(out, p->base[DLSS_OUTPUT][0], p->base[DLSS_OUTPUT][1], ow, oh, &dr)) {
        ONCE("NVN: a DLSS evaluation whose input or output rectangle lies outside its texture "
             "(input %dx%d at %d,%d of %dx%d, output %dx%d at %d,%d of %dx%d); skipped",
             p->iw, p->ih, p->base[DLSS_COLOR][0], p->base[DLSS_COLOR][1], in->width, in->height,
             n->b.w, n->b.h, p->base[DLSS_OUTPUT][0], p->base[DLSS_OUTPUT][1], out->width,
             out->height);
        return;
    }
    /* Logged at each network's first evaluation and when the sizes change
       (a title with a dynamic resolution renders a new input size into the
       same textures), up to 32 lines. */
    static uint32_t logged, last_key;
    uint32_t key = (uint32_t)sr.width * 2654435761u ^ (uint32_t)sr.height * 40503u ^
                   (uint32_t)dr.width * 97u ^ (uint32_t)dr.height ^ (uint32_t)in->format << 24;
    bool first = __atomic_add_fetch(&n->evals, 1, __ATOMIC_RELAXED) == 1;
    if ((__atomic_exchange_n(&last_key, key, __ATOMIC_RELAXED) != key || first) &&
        __atomic_fetch_add(&logged, 1, __ATOMIC_RELAXED) < 32) {
        O2N_INFO("NVN: DLSS network %u: %dx%d at %d,%d of texture %u (%dx%d, format 0x%x) copied "
                 "filtered onto %dx%d at %d,%d of texture %u (%dx%d, format 0x%x)%s",
                 n->serial, sr.width, sr.height, sr.x, sr.y, in->slot, in->width, in->height,
                 in->format, dr.width, dr.height, dr.x, dr.y, out->slot, out->width, out->height,
                 out->format, p->reset ? ", history reset" : "");
    }
    /* The copy is marked: with Bilinear + sharpening or FSR 1 for the
       scene (scene_upscale) the replay runs that upscaler in its place
       (nvn_dk.c dlss_upscale), else it is the filtered copy. */
    nvnCommandBufferBarrier(c, NVN_BARRIER_ORDER_FRAGMENTS | NVN_BARRIER_INVALIDATE_TEXTURE);
    t2t_put(c, in, NULL, &sr, out, NULL, &dr, NVN_COPY_LINEAR_FILTER, REC_T2T_DLSS);
    nvnCommandBufferBarrier(c, NVN_BARRIER_ORDER_FRAGMENTS | NVN_BARRIER_INVALIDATE_TEXTURE);
}

/* --- NVN2 entry points the Switch 1 backend cannot carry ---------------------------------
 *
 * Ray tracing, mesh shaders, DLSS, dirty tile maps, variable rate shading
 * and the other Switch 2 features below have no counterpart on the Switch 1
 * GPU, or their prototypes are not known. Each says once in the log that it
 * was called and does nothing: no argument is read, so a guessed signature
 * cannot write through a pointer, and it returns 0 in both return registers
 * (x0 and v0), which is NVN's failure (FALSE, NULL, 0, 0.0f).
 * nvnDeviceGetInteger answers 0 (unsupported) for the capability items of
 * these features. */
#define S2(name, what)                                                                             \
    static uint64_t name(void)                                                                     \
    {                                                                                              \
        static bool once_;                                                                         \
        if (!__atomic_exchange_n(&once_, true, __ATOMIC_RELAXED)) {                                \
            O2N_ERR("NVN: " #name ": " what "; it does nothing here");                            \
        }                                                                                          \
        __asm__ volatile("movi v0.2d, #0" ::: "v0");                                               \
        return 0;                                                                                  \
    }

#define S2_RT "no ray tracing on the Switch 1 GPU"
#define S2_MESH "no mesh shaders on the Switch 1 GPU"
#define S2_DLSS "no DLSS on the Switch 1 GPU"
#define S2_DTM "no dirty tile maps or colour reduction on the Switch 1 GPU"
#define S2_VRS "no variable rate shading on the Switch 1 GPU"
#define S2_HDR "no HDR output here (the picture is SDR)"
#define S2_DEVCMD "no GPU-generated commands or device messages on the Switch 1 backend"
#define S2_GL "no OpenGL interop here"
#define S2_SUB "no shader subroutines on the Switch 1 backend"
#define S2_S2U "a Switch 2 call whose prototype is not known"
/* (command buffer, compare function, reference, mask): a stencil test for
   zcull to cull by. Zcull only skips work the test would drop anyway. */
#define S2_ZCULL "a stencil hint for zcull; the picture is the same without it"

/* Calls whose doing nothing is what the Switch 1 GPU would do: scheduling
   hints (it runs the work in order anyway), the stencil hint for zcull (the
   same picture) and the DLSS debug overlay's switches (no DLSS, so no
   overlay; the stand-in draws none). Said once as a note, not an error. They
   return nothing. */
#define S2_NOP(name, what)                                                                         \
    static void name(void)                                                                         \
    {                                                                                              \
        static bool once_;                                                                         \
        if (!__atomic_exchange_n(&once_, true, __ATOMIC_RELAXED)) {                                \
            O2N_INFO("NVN: " #name ": " what "; nothing to do here");                             \
        }                                                                                          \
    }
#define S2_HINT "a Switch 2 scheduling hint (the Switch 1 GPU runs the work in order)"
#define S2_OVERLAY "the DLSS debug overlay's switch (no DLSS overlay is drawn)"

S2(nvnCommandBufferBeginDeviceCommands, S2_DEVCMD)
S2(nvnCommandBufferBindAccelerationStructure, S2_RT)
S2(nvnCommandBufferBindAccelerationStructures, S2_RT)
S2(nvnCommandBufferBindAccelerationStructuresDeferred, S2_RT)
S2(nvnCommandBufferBindDeviceMessageBuffer, S2_DEVCMD)
S2(nvnCommandBufferBindDeviceMessageBufferDeferred, S2_DEVCMD)
S2(nvnCommandBufferBindShadingRateImage, S2_VRS)
S2(nvnCommandBufferBuildAccelerationStructures, S2_RT)
S2(nvnCommandBufferCompactAccelerationStructure, S2_RT)
S2(nvnCommandBufferComputeDirtyTileMap, S2_DTM)
S2(nvnCommandBufferComputeDirtyTileMapEx, S2_DTM)
S2(nvnCommandBufferCopyAccelerationStructure, S2_RT)
S2(nvnCommandBufferDispatchRays, S2_RT)
S2(nvnCommandBufferDispatchRaysIndirect, S2_RT)
S2(nvnCommandBufferDrawMeshTasks, S2_MESH)
S2(nvnCommandBufferDrawMeshTasks3D, S2_MESH)
S2(nvnCommandBufferDrawMeshTasks3DIndirect, S2_MESH)
S2(nvnCommandBufferDrawMeshTasksIndirect, S2_MESH)
S2(nvnCommandBufferEnableExclusiveScissor, S2_S2U)
S2(nvnCommandBufferEndDeviceCommands, S2_DEVCMD)
S2(nvnCommandBufferGetAccelerationStructureVisualizationData, S2_RT)
S2(nvnCommandBufferMultiDrawMeshTasks3DIndirect, S2_MESH)
S2(nvnCommandBufferMultiDrawMeshTasks3DIndirectCount, S2_MESH)
S2(nvnCommandBufferMultiDrawMeshTasksIndirect, S2_MESH)
S2(nvnCommandBufferMultiDrawMeshTasksIndirectCount, S2_MESH)
S2(nvnCommandBufferOverrideSubtileSize, S2_DTM)
S2(nvnCommandBufferRelocateAccelerationStructure, S2_RT)
S2(nvnCommandBufferResetDeviceMessageBuffer, S2_DEVCMD)
S2(nvnCommandBufferResetDeviceMessageBufferDeferred, S2_DEVCMD)
S2(nvnCommandBufferSetColorReductionEnable, S2_DTM)
S2(nvnCommandBufferSetColorReductionThresholds, S2_DTM)
S2_NOP(nvnCommandBufferSetComputeOverlapMode, S2_HINT)
S2_NOP(nvnCommandBufferSetComputeWorkloadPriority, S2_HINT)
S2(nvnCommandBufferSetConservativeRasterMode, S2_S2U)
S2(nvnCommandBufferSetExclusiveScissor, S2_S2U)
S2(nvnCommandBufferSetExclusiveScissors, S2_S2U)
S2(nvnCommandBufferSetFloatBlendClamp, S2_S2U)
S2_NOP(nvnCommandBufferSetGraphicsWorkloadPriority, S2_HINT)
S2(nvnCommandBufferSetRepresentativeFragmentTest, S2_S2U)
S2_NOP(nvnCommandBufferSetResourceOccupancy, S2_HINT)
S2(nvnCommandBufferSetShadingRatePaletteMode, S2_VRS)
S2_NOP(nvnCommandBufferSetStencilCullCriteria, S2_ZCULL)
S2(nvnCommandBufferSetZCullZF32CompressionEnable, S2_S2U)
S2(nvnCommandBufferShadingRateImagePalette, S2_VRS)
S2(nvnCommandBufferSubmitDeviceCommands, S2_DEVCMD)
S2(nvnDeviceCalculateAccelerationStructureMemoryRequirements, S2_RT)
S2(nvnDeviceCommandBufferGetHandle, S2_DEVCMD)
S2(nvnDeviceCommandBufferSetCommandMemorySize, S2_DEVCMD)
S2(nvnDeviceCommandBufferSetComputeMemorySize, S2_DEVCMD)
S2(nvnDeviceCommandBufferSetDefaults, S2_DEVCMD)
S2(nvnDeviceCommandBufferSetDevice, S2_DEVCMD)
S2(nvnDeviceCommandBufferSetStorage, S2_DEVCMD)
S2(nvnDeviceCompactAccelerationStructure, S2_RT)
S2(nvnDeviceCopyAccelerationStructure, S2_RT)
S2(nvnDeviceGetCommandHandleMemorySize, S2_DEVCMD)
S2(nvnDeviceGetUniformBufferHandle, S2_S2U)
S2(nvnDeviceMessageBufferBeginMessages, S2_DEVCMD)
S2(nvnDeviceMessageBufferEndMessages, S2_DEVCMD)
S2(nvnDeviceMessageBufferGetNextMessage, S2_DEVCMD)
S2(nvnDeviceMessageBufferReset, S2_DEVCMD)
S2(nvnDeviceMessageBufferSetDefaults, S2_DEVCMD)
S2(nvnDeviceMessageBufferSetDevice, S2_DEVCMD)
S2(nvnDeviceMessageBufferSetStorage, S2_DEVCMD)
S2(nvnDeviceRegisterFastClearColoriIndex, S2_S2U)
S2(nvnDeviceRegisterFastClearColorIndex, S2_S2U)
S2(nvnDeviceRegisterFastClearColoruiIndex, S2_S2U)
S2(nvnDeviceRegisterFastClearDepthIndex, S2_S2U)
S2(nvnDeviceRegisterFastClearStencilIndex, S2_S2U)
S2(nvnDeviceRelocateAccelerationStructure, S2_RT)
S2(nvnDirtyTileMapParametersGetConstantColorTable, S2_DTM)
S2(nvnDirtyTileMapParametersGetDepthStencilMask, S2_DTM)
S2(nvnDirtyTileMapParametersGetExpandFootprint, S2_DTM)
S2(nvnDirtyTileMapParametersGetInputs, S2_DTM)
S2(nvnDirtyTileMapParametersGetOutputs, S2_DTM)
S2(nvnDirtyTileMapParametersGetTexture, S2_DTM)
S2(nvnDirtyTileMapParametersSetConstantColorTable, S2_DTM)
S2(nvnDirtyTileMapParametersSetDefaults, S2_DTM)
S2(nvnDirtyTileMapParametersSetDepthStencilMask, S2_DTM)
S2(nvnDirtyTileMapParametersSetExpandFootprint, S2_DTM)
S2(nvnDirtyTileMapParametersSetInputs, S2_DTM)
S2(nvnDirtyTileMapParametersSetOutputs, S2_DTM)
S2(nvnDirtyTileMapParametersSetTexture, S2_DTM)
S2(nvnDlssNetworkBuilderGetDevice, S2_DLSS)
S2(nvnDlssNetworkBuilderGetFlags, S2_DLSS)
S2(nvnDlssNetworkBuilderGetMaxEvaluationEntries, S2_DLSS)
S2(nvnDlssNetworkBuilderGetMemory, S2_DLSS)
S2(nvnDlssNetworkBuilderGetMemorySize, S2_DLSS)
S2(nvnDlssNetworkBuilderGetMethod, S2_DLSS)
S2(nvnDlssNetworkBuilderGetOutputResolution, S2_DLSS)
S2(nvnDlssNetworkBuilderGetPreset, S2_DLSS)
S2(nvnDlssNetworkBuilderGetTextureIDs, S2_DLSS)
S2(nvnDlssNetworkBuilderGetTexturePool, S2_DLSS)
S2(nvnDlssParametersGetBiasCurrentColorSubrectangleBase, S2_DLSS)
S2(nvnDlssParametersGetDepthSubrectangleBase, S2_DLSS)
S2(nvnDlssParametersGetEvaluationIndex, S2_DLSS)
S2(nvnDlssParametersGetHistoryReset, S2_DLSS)
S2(nvnDlssParametersGetInputColorSubrectangleBase, S2_DLSS)
S2(nvnDlssParametersGetInputSubrectangleSize, S2_DLSS)
S2(nvnDlssParametersGetJitterOffset, S2_DLSS)
S2(nvnDlssParametersGetMotionVectorScale, S2_DLSS)
S2(nvnDlssParametersGetMotionVectorSubrectangleBase, S2_DLSS)
S2(nvnDlssParametersGetOutputSubrectangleBase, S2_DLSS)
S2(nvnDlssParametersGetPreExposure, S2_DLSS)
S2_NOP(nvnDlssParametersSetOverlayDebugLayer, S2_OVERLAY)
S2_NOP(nvnDlssParametersSetOverlayFullScreen, S2_OVERLAY)
S2_NOP(nvnDlssParametersSetOverlayJitterDebug, S2_OVERLAY)
S2_NOP(nvnDlssParametersSetOverlayShowNans, S2_OVERLAY)
S2(nvnEventBuilderGetStorage, S2_S2U)
S2(nvnMultisampleStateGetSampleLocations, S2_S2U)
S2(nvnProgramBuilderGetDebugDataHashes, S2_S2U)
S2(nvnProgramBuilderGetMaxCallableRecursionDepth, S2_RT)
S2(nvnProgramBuilderGetMaxTraceRecursionDepth, S2_RT)
S2(nvnProgramBuilderGetProgramRayTracingFlags, S2_RT)
S2(nvnProgramBuilderGetRayTracingModuleCount, S2_RT)
S2(nvnProgramBuilderGetRayTracingModuleData, S2_RT)
S2(nvnProgramBuilderGetSubroutineLinkage, S2_SUB)
S2(nvnProgramBuilderGetSubroutineLinkageCount, S2_SUB)
S2(nvnProgramBuilderSetMaxCallableRecursionDepth, S2_RT)
S2(nvnProgramBuilderSetMaxTraceRecursionDepth, S2_RT)
S2(nvnProgramBuilderSetProgramRayTracingFlags, S2_RT)
S2(nvnProgramBuilderSetRayTracingModules, S2_RT)
S2(nvnProgramBuilderSetSubroutineLinkage, S2_SUB)
S2(nvnProgramGetDeviceComputeMemorySize, S2_DEVCMD)
S2(nvnProgramGetShaderGroupHandle, S2_RT)
S2(nvnProgramGetSubtileSize, S2_DTM)
S2(nvnQueueGetTotalRayTracingMemoryUsed, S2_RT)
S2(nvnSyncCreateGLSync, S2_GL)
S2(nvnSyncInitializeFromFencedGLSync, S2_GL)
S2(nvnWindowBuilderGetHdrContentMetadata, S2_HDR)
S2(nvnWindowBuilderGetHdrDisplayMetadata, S2_HDR)
S2(nvnWindowBuilderSetHdrContentMetadata, S2_HDR)
S2(nvnWindowBuilderSetHdrDisplayMetadata, S2_HDR)
S2(nvnWindowGetHdrContentMetadata, S2_HDR)
S2(nvnWindowGetHdrDisplayMetadata, S2_HDR)
S2(nvnWindowSetHdrContentMetadata, S2_HDR)
S2(nvnWindowSetHdrDisplayMetadata, S2_HDR)

#undef S2_RT
#undef S2_MESH
#undef S2_DLSS
#undef S2_DTM
#undef S2_VRS
#undef S2_HDR
#undef S2_DEVCMD
#undef S2_GL
#undef S2_SUB
#undef S2_HINT
#undef S2_S2U

/* Commands with no effect on this backend's output: tiled caching (the
   Switch 1 GPU's binning is driven by deko3d itself), scratch memory
   (deko3d's queue owns it), debug groups, labels and markers, GPU
   checkpoints (crash breadcrumbs), and saving or restoring ZCull data
   (deko3d keeps no ZCull state to save; depth tests stay exact). */
static void nvn_ignored(void)
{
}

/* --- the table --------------------------------------------------------------------------- */

typedef struct {
    const char *name;
    void *fn;
} Entry;

#define E(f) {#f, (void *)&f}
#define EI(name) {name, (void *)&nvn_ignored}

static const Entry g_entries[] = {
    E(nvnDeviceBuilderSetDefaults),
    E(nvnDeviceBuilderSetFlags),
    E(nvnDeviceInitialize),
    E(nvnDeviceFinalize),
    E(nvnDeviceGetInteger),
    E(nvnDeviceSetWindowOriginMode),
    E(nvnDeviceSetDepthMode),
    E(nvnDeviceGetTextureHandle),
    E(nvnDeviceGetImageHandle),
    E(nvnDeviceFinalizeCommandHandle),
    E(nvnQueueBuilderSetDefaults),
    E(nvnQueueBuilderSetDevice),
    E(nvnQueueBuilderSetFlags),
    E(nvnQueueBuilderSetCommandMemorySize),
    E(nvnQueueBuilderSetComputeMemorySize),
    E(nvnQueueBuilderSetControlMemorySize),
    E(nvnQueueBuilderSetCommandFlushThreshold),
    E(nvnQueueBuilderSetPrimaryQueue),
    E(nvnQueueInitialize),
    E(nvnQueueFinalize),
    E(nvnQueueSubmitCommands),
    E(nvnQueueFlush),
    E(nvnQueueFinish),
    E(nvnQueueFenceSync),
    E(nvnQueueWaitSync),
    E(nvnQueuePresentTexture),
    E(nvnSyncInitialize),
    E(nvnSyncFinalize),
    E(nvnSyncWait),
    E(nvnMemoryPoolBuilderSetDefaults),
    E(nvnMemoryPoolBuilderSetDevice),
    E(nvnMemoryPoolBuilderSetFlags),
    E(nvnMemoryPoolBuilderSetStorage),
    E(nvnMemoryPoolInitialize),
    E(nvnMemoryPoolFinalize),
    E(nvnMemoryPoolMap),
    E(nvnMemoryPoolFlushMappedRange),
    E(nvnMemoryPoolInvalidateMappedRange),
    E(nvnMemoryPoolGetBufferAddress),
    E(nvnMemoryPoolGetFlags),
    E(nvnBufferBuilderSetDefaults),
    E(nvnBufferBuilderSetDevice),
    E(nvnBufferBuilderSetStorage),
    E(nvnBufferInitialize),
    E(nvnBufferFinalize),
    E(nvnBufferGetAddress),
    E(nvnBufferGetMemoryPool),
    E(nvnBufferGetSize),
    E(nvnBufferMap),
    E(nvnBufferFlushMappedRange),
    E(nvnBufferInvalidateMappedRange),
    E(nvnTextureBuilderSetDefaults),
    E(nvnTextureBuilderSetDevice),
    E(nvnTextureBuilderSetFlags),
    E(nvnTextureBuilderSetTarget),
    E(nvnTextureBuilderSetFormat),
    E(nvnTextureBuilderSetWidth),
    E(nvnTextureBuilderSetHeight),
    E(nvnTextureBuilderSetDepth),
    E(nvnTextureBuilderSetSize1D),
    E(nvnTextureBuilderSetSize2D),
    E(nvnTextureBuilderSetSize3D),
    E(nvnTextureBuilderSetLevels),
    E(nvnTextureBuilderSetSamples),
    E(nvnTextureBuilderSetStride),
    E(nvnTextureBuilderSetStorage),
    E(nvnTextureBuilderSetPackagedTextureLayout),
    E(nvnTextureBuilderGetWidth),
    E(nvnTextureBuilderGetHeight),
    E(nvnTextureBuilderGetStorageSize),
    E(nvnTextureBuilderGetStorageAlignment),
    E(nvnTextureInitialize),
    E(nvnTextureFinalize),
    E(nvnTextureGetWidth),
    E(nvnTextureGetHeight),
    E(nvnTextureGetFormat),
    E(nvnTextureGetFlags),
    E(nvnTextureGetTarget),
    E(nvnTextureGetStorageSize),
    E(nvnTextureWriteTexels),
    E(nvnTextureReadTexels),
    E(nvnTextureFlushTexels),
    E(nvnTextureInvalidateTexels),
    E(nvnTextureViewSetDefaults),
    E(nvnTextureViewSetLevels),
    E(nvnTextureViewSetLayers),
    E(nvnTextureViewSetFormat),
    E(nvnTextureViewSetTarget),
    E(nvnTextureViewSetSwizzle),
    E(nvnTextureViewSetDepthStencilMode),
    E(nvnTexturePoolInitialize),
    E(nvnTexturePoolFinalize),
    E(nvnTexturePoolGetMemoryPool),
    E(nvnTexturePoolGetMemoryOffset),
    E(nvnTexturePoolGetSize),
    E(nvnTexturePoolRegisterTexture),
    E(nvnTexturePoolRegisterImage),
    E(nvnSamplerPoolInitialize),
    {"nvnSamplerPoolFinalize", (void *)&nvnTexturePoolFinalize},
    {"nvnSamplerPoolGetMemoryPool", (void *)&nvnTexturePoolGetMemoryPool},
    {"nvnSamplerPoolGetMemoryOffset", (void *)&nvnTexturePoolGetMemoryOffset},
    {"nvnSamplerPoolGetSize", (void *)&nvnTexturePoolGetSize},
    E(nvnSamplerPoolRegisterSampler),
    E(nvnSamplerPoolRegisterSamplerBuilder),
    E(nvnSamplerBuilderSetDevice),
    E(nvnSamplerBuilderSetMinMagFilter),
    E(nvnSamplerBuilderSetWrapMode),
    E(nvnSamplerBuilderSetLodClamp),
    E(nvnSamplerBuilderSetLodBias),
    E(nvnSamplerBuilderSetCompare),
    E(nvnSamplerBuilderSetBorderColor),
    E(nvnSamplerBuilderSetMaxAnisotropy),
    E(nvnSamplerBuilderSetReductionFilter),
    E(nvnSamplerInitialize),
    E(nvnSamplerFinalize),
    E(nvnProgramInitialize),
    E(nvnProgramSetShaders),
    E(nvnProgramFinalize),
    E(nvnWindowBuilderSetDefaults),
    E(nvnWindowBuilderSetDevice),
    E(nvnWindowBuilderSetNativeWindow),
    E(nvnWindowBuilderSetPresentInterval),
    E(nvnWindowBuilderSetTextures),
    E(nvnWindowInitialize),
    E(nvnWindowFinalize),
    E(nvnWindowAcquireTexture),
    E(nvnWindowGetPresentInterval),
    E(nvnWindowSetPresentInterval),
    E(nvnWindowSetCrop),
    E(nvnCommandBufferInitialize),
    E(nvnCommandBufferFinalize),
    E(nvnCommandBufferSetMemoryCallback),
    E(nvnCommandBufferSetMemoryCallbackData),
    E(nvnCommandBufferAddCommandMemory),
    E(nvnCommandBufferAddControlMemory),
    E(nvnCommandBufferBeginRecording),
    E(nvnCommandBufferEndRecording),
    E(nvnCommandBufferGetCommandMemoryUsed),
    E(nvnCommandBufferGetControlMemoryUsed),
    E(nvnCommandBufferSetRecordingMode),
    E(nvnCommandBufferSetCopyRowStride),
    E(nvnCommandBufferSetCopyImageStride),
    E(nvnCommandBufferSetRenderTargets),
    E(nvnCommandBufferSetViewports),
    E(nvnCommandBufferSetViewport),
    E(nvnCommandBufferSetDepthRanges),
    E(nvnCommandBufferSetDepthRange),
    E(nvnCommandBufferSetScissors),
    E(nvnCommandBufferSetScissor),
    E(nvnCommandBufferClearColor),
    E(nvnCommandBufferClearDepthStencil),
    E(nvnCommandBufferBindProgram),
    E(nvnCommandBufferBindUniformBuffer),
    E(nvnCommandBufferBindStorageBuffer),
    E(nvnCommandBufferBindVertexBuffer),
    E(nvnCommandBufferBindTexture),
    E(nvnCommandBufferBindImage),
    E(nvnCommandBufferBindVertexAttribState),
    E(nvnCommandBufferBindVertexStreamState),
    E(nvnCommandBufferBindBlendState),
    E(nvnCommandBufferBindColorState),
    E(nvnCommandBufferBindChannelMaskState),
    E(nvnCommandBufferBindDepthStencilState),
    E(nvnCommandBufferBindPolygonState),
    E(nvnCommandBufferBindMultisampleState),
    E(nvnCommandBufferSetTexturePool),
    E(nvnCommandBufferSetSamplerPool),
    E(nvnCommandBufferDrawArrays),
    E(nvnCommandBufferDrawArraysInstanced),
    E(nvnCommandBufferDrawElements),
    E(nvnCommandBufferDrawElementsBaseVertex),
    E(nvnCommandBufferDrawElementsInstanced),
    E(nvnCommandBufferDrawArraysIndirect),
    E(nvnCommandBufferDrawElementsIndirect),
    E(nvnCommandBufferDispatchCompute),
    E(nvnCommandBufferBarrier),
    E(nvnCommandBufferFenceSync),
    E(nvnCommandBufferWaitSync),
    E(nvnCommandBufferCopyBufferToBuffer),
    E(nvnCommandBufferCopyBufferToTexture),
    E(nvnCommandBufferCopyTextureToTexture),
    E(nvnCommandBufferCopyTextureToBuffer),
    E(nvnCommandBufferSetPrimitiveRestart),
    E(nvnCommandBufferSetPatchSize),
    E(nvnCommandBufferSetRasterizerDiscard),
    E(nvnCommandBufferSetPolygonOffsetClamp),
    E(nvnCommandBufferSetDepthBounds),
    E(nvnCommandBufferSetStencilMask),
    E(nvnCommandBufferSetStencilRef),
    E(nvnCommandBufferSetStencilValueMask),
    E(nvnCommandBufferReportCounter),
    E(nvnCommandBufferResetCounter),
    E(nvnCommandBufferBeginTransformFeedback),
    E(nvnCommandBufferEndTransformFeedback),
    E(nvnCommandBufferBindTransformFeedbackBuffer),
    E(nvnCommandBufferDrawTransformFeedback),
    E(nvnCommandBufferSetTiledCacheAction),
    E(nvnCommandBufferSetTiledCacheTileSize),
    EI("nvnCommandBufferSetShaderScratchMemory"),
    EI("nvnCommandBufferPushDebugGroupGraphics"),
    EI("nvnCommandBufferPopDebugGroupGraphics"),
    EI("nvnCommandBufferPushDebugGroupCompute"),
    EI("nvnCommandBufferPopDebugGroupCompute"),
    EI("nvnCommandBufferInsertDebugMarker"),
    EI("nvnTexturePoolSetDebugLabel"),
    EI("nvnSamplerPoolSetDebugLabel"),
    EI("nvnMemoryPoolSetDebugLabel"),
    EI("nvnTextureSetDebugLabel"),
    EI("nvnBufferSetDebugLabel"),
    EI("nvnProgramSetDebugLabel"),
    EI("nvnSyncSetDebugLabel"),
    EI("nvnQueueSetDebugLabel"),
    EI("nvnWindowSetDebugLabel"),
    EI("nvnCommandBufferSetDebugLabel"),
    EI("nvnSamplerSetDebugLabel"),
    /* More NVN entry points: */
    E(nvnCommandBufferBindCoverageModulationTable),
    E(nvnCommandBufferBindImages),
    E(nvnCommandBufferBindSeparateSampler),
    E(nvnCommandBufferBindSeparateSamplers),
    E(nvnCommandBufferBindSeparateTexture),
    E(nvnCommandBufferBindSeparateTextures),
    E(nvnCommandBufferBindStorageBuffers),
    E(nvnCommandBufferBindTextures),
    E(nvnCommandBufferBindTransformFeedbackBuffers),
    E(nvnCommandBufferBindUniformBuffers),
    E(nvnCommandBufferBindVertexBuffers),
    E(nvnCommandBufferCallCommands),
    E(nvnCommandBufferClearBuffer),
    E(nvnCommandBufferClearColori),
    E(nvnCommandBufferClearColorui),
    E(nvnCommandBufferClearTexture),
    E(nvnCommandBufferClearTexturei),
    E(nvnCommandBufferClearTextureui),
    E(nvnCommandBufferCopyCommands),
    E(nvnCommandBufferDiscardColor),
    E(nvnCommandBufferDiscardDepthStencil),
    E(nvnCommandBufferDispatchComputeIndirect),
    E(nvnCommandBufferDownsample),
    E(nvnCommandBufferDownsampleTextureView),
    E(nvnCommandBufferDrawTexture),
    E(nvnCommandBufferGetCommandMemoryFree),
    E(nvnCommandBufferGetCommandMemorySize),
    E(nvnCommandBufferGetControlMemoryFree),
    E(nvnCommandBufferGetControlMemorySize),
    E(nvnCommandBufferGetCopyImageStride),
    E(nvnCommandBufferGetCopyRowStride),
    E(nvnCommandBufferGetMemoryCallback),
    E(nvnCommandBufferGetMemoryCallbackData),
    E(nvnCommandBufferIsRecording),
    E(nvnCommandBufferMultiDrawArraysIndirectCount),
    E(nvnCommandBufferMultiDrawElementsIndirectCount),
    E(nvnCommandBufferPauseTransformFeedback),
    E(nvnCommandBufferReportValue),
    E(nvnCommandBufferResolveDepthBuffer),
    E(nvnCommandBufferResumeTransformFeedback),
    E(nvnCommandBufferSetAlphaRef),
    E(nvnCommandBufferSetBlendColor),
    E(nvnCommandBufferSetCommandMemoryCallbackEnabled),
    E(nvnCommandBufferSetComputeEnable),
    E(nvnCommandBufferSetComputeEnableConditional),
    E(nvnCommandBufferSetConservativeRasterDilate),
    E(nvnCommandBufferSetConservativeRasterEnable),
    E(nvnCommandBufferSetControlMemoryCallbackEnabled),
    E(nvnCommandBufferSetCopyEnable),
    E(nvnCommandBufferSetCopyEnableConditional),
    E(nvnCommandBufferSetDepthClamp),
    E(nvnCommandBufferSetInnerTessellationLevels),
    E(nvnCommandBufferSetLineWidth),
    E(nvnCommandBufferSetOuterTessellationLevels),
    E(nvnCommandBufferSetPointSize),
    E(nvnCommandBufferSetProgramSubroutines),
    E(nvnCommandBufferSetRenderEnable),
    E(nvnCommandBufferSetRenderEnableConditional),
    E(nvnCommandBufferSetSampleMask),
    E(nvnCommandBufferSetSubpixelPrecisionBias),
    E(nvnCommandBufferSetViewportSwizzles),
    E(nvnCommandBufferSignalEvent),
    E(nvnCommandBufferTiledDownsample),
    E(nvnCommandBufferTiledDownsampleTextureView),
    E(nvnCommandBufferUpdateUniformBuffer),
    E(nvnCommandBufferWaitEvent),
    E(nvnDeviceGenerateDebugDomainId),
    E(nvnDeviceGetCurrentTimestampInNanoseconds),
    E(nvnDeviceGetSeparateSamplerHandle),
    E(nvnDeviceGetSeparateTextureHandle),
    E(nvnDeviceGetTexelFetchHandle),
    E(nvnDeviceGetTimestampInNanoseconds),
    E(nvnDeviceInstallDebugCallback),
    E(nvnDeviceIsExternalDebuggerAttached),
    E(nvnDeviceRegisterFastClearColor),
    E(nvnDeviceRegisterFastClearColori),
    E(nvnDeviceRegisterFastClearColorui),
    E(nvnDeviceRegisterFastClearDepth),
    E(nvnDeviceRegisterFastClearStencil),
    E(nvnDeviceSetIntermediateShaderCache),
    E(nvnDeviceWalkDebugDatabase),
    E(nvnEventFinalize),
    E(nvnEventGetValue),
    E(nvnEventInitialize),
    E(nvnEventSignal),
    E(nvnMemoryPoolMapVirtual),
    E(nvnProgramBuilderGetDevice),
    E(nvnProgramBuilderGetSampleShading),
    E(nvnProgramBuilderGetShaderCount),
    E(nvnProgramBuilderGetShaders),
    E(nvnProgramBuilderSetDefaults),
    E(nvnProgramBuilderSetDevice),
    E(nvnProgramBuilderSetSampleShading),
    E(nvnProgramBuilderSetShaders),
    E(nvnProgramGetScratchBytesPerWarp),
    E(nvnProgramInitializeFromBuilder),
    E(nvnProgramSetSampleShading),
    E(nvnProgramSetShadersExt),
    E(nvnProgramSetSubroutineLinkage),
    E(nvnQueueGetError),
    E(nvnQueueGetTotalCommandMemoryUsed),
    E(nvnQueueGetTotalComputeMemoryUsed),
    E(nvnQueueGetTotalControlMemoryUsed),
    E(nvnQueueResetMemoryUsageCounts),
    E(nvnTextureBuilderGetViewOffset),
    E(nvnTextureGetViewOffset),
    E(nvnTextureReadTexelsStrided),
    E(nvnTextureWriteTexelsStrided),
    E(nvnWindowSetNumActiveTextures),
    EI("nvnCommandBufferInsertCheckpointDynamic"),
    EI("nvnCommandBufferInsertCheckpointStatic"),
    EI("nvnCommandBufferInsertDebugMarkerCompute"),
    EI("nvnCommandBufferInsertDebugMarkerGraphics"),
    EI("nvnCommandBufferPopDebugGroup"),
    EI("nvnCommandBufferPushDebugGroup"),
    EI("nvnCommandBufferRestoreZCullData"),
    EI("nvnCommandBufferSaveZCullData"),
    EI("nvnDeviceSetAutomaticCheckpointsByDebugGroup"),
    EI("nvnDeviceSetAutomaticCheckpointsEnable"),
    EI("nvnDeviceSetAutomaticCheckpointsMask"),
    EI("nvnDeviceSetAutomaticCheckpointsSamplingInterval"),
    EI("nvnDeviceSetCheckpointCallStacksEnable"),
    EI("nvnDeviceSetCheckpointMaxCallStacksDepth"),
    EI("nvnDeviceSetDebugLabel"),
    EI("nvnProgramBuilderSetDebugDataHashes"),
    /* NVN2 entry points with no Switch 1 counterpart (S2): */
    E(nvnCommandBufferBeginDeviceCommands),
    E(nvnCommandBufferBindAccelerationStructure),
    E(nvnCommandBufferBindAccelerationStructures),
    E(nvnCommandBufferBindAccelerationStructuresDeferred),
    E(nvnCommandBufferBindDeviceMessageBuffer),
    E(nvnCommandBufferBindDeviceMessageBufferDeferred),
    E(nvnCommandBufferBindImagesDeferred),
    E(nvnCommandBufferBindSeparateSamplersDeferred),
    E(nvnCommandBufferBindSeparateTexturesDeferred),
    E(nvnCommandBufferBindShadingRateImage),
    E(nvnCommandBufferBindStorageBuffersDeferred),
    E(nvnCommandBufferBindTexturesDeferred),
    E(nvnCommandBufferBindUniformBuffersDeferred),
    E(nvnCommandBufferBuildAccelerationStructures),
    E(nvnCommandBufferCompactAccelerationStructure),
    E(nvnCommandBufferComputeDirtyTileMap),
    E(nvnCommandBufferComputeDirtyTileMapEx),
    E(nvnCommandBufferCopyAccelerationStructure),
    E(nvnCommandBufferDispatchRays),
    E(nvnCommandBufferDispatchRaysIndirect),
    E(nvnCommandBufferDrawMeshTasks),
    E(nvnCommandBufferDrawMeshTasks3D),
    E(nvnCommandBufferDrawMeshTasks3DIndirect),
    E(nvnCommandBufferDrawMeshTasksIndirect),
    E(nvnCommandBufferEnableExclusiveScissor),
    E(nvnCommandBufferEndDeviceCommands),
    E(nvnCommandBufferEvaluateDlss),
    E(nvnCommandBufferGetAccelerationStructureVisualizationData),
    E(nvnCommandBufferMultiDrawMeshTasks3DIndirect),
    E(nvnCommandBufferMultiDrawMeshTasks3DIndirectCount),
    E(nvnCommandBufferMultiDrawMeshTasksIndirect),
    E(nvnCommandBufferMultiDrawMeshTasksIndirectCount),
    E(nvnCommandBufferOverrideSubtileSize),
    E(nvnCommandBufferPushComputeConstants),
    E(nvnCommandBufferPushComputeConstantsDeferred),
    E(nvnCommandBufferPushGraphicsConstants),
    E(nvnCommandBufferPushGraphicsConstantsDeferred),
    E(nvnCommandBufferRelocateAccelerationStructure),
    E(nvnCommandBufferResetDeviceMessageBuffer),
    E(nvnCommandBufferResetDeviceMessageBufferDeferred),
    E(nvnCommandBufferSetColorReductionEnable),
    E(nvnCommandBufferSetColorReductionThresholds),
    E(nvnCommandBufferSetComputeOverlapMode),
    E(nvnCommandBufferSetComputeWorkloadPriority),
    E(nvnCommandBufferSetConservativeRasterMode),
    E(nvnCommandBufferSetExclusiveScissor),
    E(nvnCommandBufferSetExclusiveScissors),
    E(nvnCommandBufferSetFloatBlendClamp),
    E(nvnCommandBufferSetGeometryProcessingMode),
    E(nvnCommandBufferSetGraphicsWorkloadPriority),
    E(nvnCommandBufferSetProvokingVertexMode),
    E(nvnCommandBufferSetRepresentativeFragmentTest),
    E(nvnCommandBufferSetResourceOccupancy),
    E(nvnCommandBufferSetShadingRatePaletteMode),
    E(nvnCommandBufferSetStencilCullCriteria),
    E(nvnCommandBufferSetZCullZF32CompressionEnable),
    E(nvnCommandBufferShadingRateImagePalette),
    E(nvnCommandBufferSubmitDeviceCommands),
    E(nvnDeviceCalculateAccelerationStructureMemoryRequirements),
    E(nvnDeviceCommandBufferGetHandle),
    E(nvnDeviceCommandBufferSetCommandMemorySize),
    E(nvnDeviceCommandBufferSetComputeMemorySize),
    E(nvnDeviceCommandBufferSetDefaults),
    E(nvnDeviceCommandBufferSetDevice),
    E(nvnDeviceCommandBufferSetStorage),
    E(nvnDeviceCompactAccelerationStructure),
    E(nvnDeviceCopyAccelerationStructure),
    E(nvnDeviceGetCommandHandleMemorySize),
    E(nvnDeviceGetUniformBufferHandle),
    E(nvnDeviceMessageBufferBeginMessages),
    E(nvnDeviceMessageBufferEndMessages),
    E(nvnDeviceMessageBufferGetNextMessage),
    E(nvnDeviceMessageBufferReset),
    E(nvnDeviceMessageBufferSetDefaults),
    E(nvnDeviceMessageBufferSetDevice),
    E(nvnDeviceMessageBufferSetStorage),
    E(nvnDeviceRegisterFastClearColoriIndex),
    E(nvnDeviceRegisterFastClearColorIndex),
    E(nvnDeviceRegisterFastClearColoruiIndex),
    E(nvnDeviceRegisterFastClearDepthIndex),
    E(nvnDeviceRegisterFastClearStencilIndex),
    E(nvnDeviceRelocateAccelerationStructure),
    E(nvnDirtyTileMapParametersGetConstantColorTable),
    E(nvnDirtyTileMapParametersGetDepthStencilMask),
    E(nvnDirtyTileMapParametersGetExpandFootprint),
    E(nvnDirtyTileMapParametersGetInputs),
    E(nvnDirtyTileMapParametersGetOutputs),
    E(nvnDirtyTileMapParametersGetTexture),
    E(nvnDirtyTileMapParametersSetConstantColorTable),
    E(nvnDirtyTileMapParametersSetDefaults),
    E(nvnDirtyTileMapParametersSetDepthStencilMask),
    E(nvnDirtyTileMapParametersSetExpandFootprint),
    E(nvnDirtyTileMapParametersSetInputs),
    E(nvnDirtyTileMapParametersSetOutputs),
    E(nvnDirtyTileMapParametersSetTexture),
    E(nvnDlssNetworkBuilderGetDevice),
    E(nvnDlssNetworkBuilderGetFlags),
    E(nvnDlssNetworkBuilderGetMaxEvaluationEntries),
    E(nvnDlssNetworkBuilderGetMemory),
    E(nvnDlssNetworkBuilderGetMemorySize),
    E(nvnDlssNetworkBuilderGetMethod),
    E(nvnDlssNetworkBuilderGetOptimalSettings),
    E(nvnDlssNetworkBuilderGetOutputResolution),
    E(nvnDlssNetworkBuilderGetPreset),
    E(nvnDlssNetworkBuilderGetStorageSize),
    E(nvnDlssNetworkBuilderGetTextureIDs),
    E(nvnDlssNetworkBuilderGetTexturePool),
    E(nvnDlssNetworkBuilderSetDefaults),
    E(nvnDlssNetworkBuilderSetDevice),
    E(nvnDlssNetworkBuilderSetFlags),
    E(nvnDlssNetworkBuilderSetMaxEvaluationEntries),
    E(nvnDlssNetworkBuilderSetMethod),
    E(nvnDlssNetworkBuilderSetOutputResolution),
    E(nvnDlssNetworkBuilderSetPreset),
    E(nvnDlssNetworkBuilderSetStorage),
    E(nvnDlssNetworkBuilderSetTextureIDs),
    E(nvnDlssNetworkFinalize),
    E(nvnDlssNetworkInitialize),
    E(nvnDlssNetworkResize),
    E(nvnDlssParametersGetBiasCurrentColorSubrectangleBase),
    E(nvnDlssParametersGetDepthSubrectangleBase),
    E(nvnDlssParametersGetEvaluationIndex),
    E(nvnDlssParametersGetHistoryReset),
    E(nvnDlssParametersGetInputColorSubrectangleBase),
    E(nvnDlssParametersGetInputSubrectangleSize),
    E(nvnDlssParametersGetJitterOffset),
    E(nvnDlssParametersGetMotionVectorScale),
    E(nvnDlssParametersGetMotionVectorSubrectangleBase),
    E(nvnDlssParametersGetOutputSubrectangleBase),
    E(nvnDlssParametersGetPreExposure),
    E(nvnDlssParametersSetBiasCurrentColorMask),
    E(nvnDlssParametersSetBiasCurrentColorSubrectangleBase),
    E(nvnDlssParametersSetDefaults),
    E(nvnDlssParametersSetDepth),
    E(nvnDlssParametersSetDepthSubrectangleBase),
    E(nvnDlssParametersSetEvaluationIndex),
    E(nvnDlssParametersSetExposureTexture),
    E(nvnDlssParametersSetHistoryReset),
    E(nvnDlssParametersSetInputColor),
    E(nvnDlssParametersSetInputColorSubrectangleBase),
    E(nvnDlssParametersSetInputSubrectangleSize),
    E(nvnDlssParametersSetJitterOffset),
    E(nvnDlssParametersSetMotionVectors),
    E(nvnDlssParametersSetMotionVectorScale),
    E(nvnDlssParametersSetMotionVectorSubrectangleBase),
    E(nvnDlssParametersSetOutputColor),
    E(nvnDlssParametersSetOutputSubrectangleBase),
    E(nvnDlssParametersSetOverlayDebugLayer),
    E(nvnDlssParametersSetOverlayFullScreen),
    E(nvnDlssParametersSetOverlayJitterDebug),
    E(nvnDlssParametersSetOverlayShowNans),
    E(nvnDlssParametersSetPreExposure),
    E(nvnEventBuilderGetStorage),
    E(nvnMultisampleStateGetSampleLocations),
    E(nvnProgramBuilderGetDebugDataHashes),
    E(nvnProgramBuilderGetMaxCallableRecursionDepth),
    E(nvnProgramBuilderGetMaxTraceRecursionDepth),
    E(nvnProgramBuilderGetProgramRayTracingFlags),
    E(nvnProgramBuilderGetRayTracingModuleCount),
    E(nvnProgramBuilderGetRayTracingModuleData),
    E(nvnProgramBuilderGetSubroutineLinkage),
    E(nvnProgramBuilderGetSubroutineLinkageCount),
    E(nvnProgramBuilderSetMaxCallableRecursionDepth),
    E(nvnProgramBuilderSetMaxTraceRecursionDepth),
    E(nvnProgramBuilderSetProgramRayTracingFlags),
    E(nvnProgramBuilderSetRayTracingModules),
    E(nvnProgramBuilderSetSubroutineLinkage),
    E(nvnProgramGetDeviceComputeMemorySize),
    E(nvnProgramGetShaderGroupHandle),
    E(nvnProgramGetSubtileSize),
    E(nvnQueueGetTotalRayTracingMemoryUsed),
    E(nvnSyncCreateGLSync),
    E(nvnSyncInitializeFromFencedGLSync),
    E(nvnWindowBuilderGetHdrContentMetadata),
    E(nvnWindowBuilderGetHdrDisplayMetadata),
    E(nvnWindowBuilderSetHdrContentMetadata),
    E(nvnWindowBuilderSetHdrDisplayMetadata),
    E(nvnWindowGetHdrContentMetadata),
    E(nvnWindowGetHdrDisplayMetadata),
    E(nvnWindowSetHdrContentMetadata),
    E(nvnWindowSetHdrDisplayMetadata),
};

/* --- movie frames (movie.c) ----------------------------------------------------- */

static const uint32_t k_bad = MAKERESULT(Module_Libnx, LibnxError_BadInput);

bool o2n_nvn_movie_texture(const void *p, int *w, int *h, uint32_t *format)
{
    const NvnTex *t = p;
    if (!t || t->magic != NVN_TEX_MAGIC || !t->slot) {
        return false;
    }
    *w = t->width;
    *h = t->height;
    *format = t->format;
    return true;
}

uint32_t o2n_nvn_movie_write(const void *p, const void *rgba, int w, int h)
{
    const NvnTex *t = p;
    if (!t || t->magic != NVN_TEX_MAGIC || !rgba || w <= 0 || h <= 0 || w > t->width ||
        h > t->height) {
        return k_bad;
    }
    NvnCopyRegion r = {0, 0, 0, w, h, 1};
    size_t row, bytes;
    uint8_t *dst = texel_base(t, &r, &row, &bytes);
    if (dst) {
        const uint8_t *s = rgba;
        for (int y = 0; y < h; y++) {
            o2n_memcpy(dst + (size_t)y * row, s + (size_t)y * (size_t)w * 4, (size_t)w * 4);
        }
        return 0;
    }
    NvnCall c = {.op = NC_TEXELS, .a = {0, t->slot, 0}, .p = {NULL, &r, rgba}};
    return rpc(&c);
}

uint32_t o2n_nvn_movie_signal(void *p)
{
    uint32_t slot = sync_slot(p);
    if (!slot) {
        return k_bad;
    }
    NvnCall c = {.op = NC_SYNC_SIGNAL, .a = {slot}};
    return rpc(&c);
}

void *o2n_nvn_lookup(const char *name)
{
    for (unsigned i = 0; i < sizeof(g_entries) / sizeof(g_entries[0]); i++) {
        if (o2n_strcmp(g_entries[i].name, name) == 0) {
            return g_entries[i].fn;
        }
    }
    return o2n_nvn_state_lookup(name);
}

unsigned o2n_nvn_implemented(void)
{
    return (unsigned)(sizeof(g_entries) / sizeof(g_entries[0]) + o2n_nvn_state_count);
}
