/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* --- flight recorder (diagnostic) ---------------------------------------------------
 *
 * For each of the first FR_QUEUES queues a ring of the newest FR_N records.
 * Three things print from it: the report about a dead GPU channel, the one
 * about a stall, and the destination-alpha capture. To keep it cheap, an
 * entry is only the address of the record in the game's command memory, and
 * the contents are fetched for the printout; by then the game may have
 * written over them, in which case they are left out. The printouts are info
 * lines, so without those in the log nothing is recorded (RX_FR). */
#define FR_QUEUES 4u
#define FR_N 32768u         /* a power of two; the GPU can be ten lists behind, 17600 records */
#define FR_FAULT_MAX 24000u /* the most a report lists of what the GPU had not finished */
#define FR_DUMP_MAX 1600u   /* the most any other list has */
#define FR_ADDR_MASK 0xFFFFFFFFFFFFull /* the 48 bits an address has */
typedef struct {
    uint64_t at_op; /* the op over the 48 bits of the payload's address; 0: free */
    uint16_t size;  /* of the payload */
    uint16_t index; /* the low bits of the record's number */
    uint32_t w0;    /* the payload's first word, 0 without a payload */
} FrEntry;
_Static_assert(sizeof(FrEntry) == 16, "4 in a cache line: more of them slows all records");
_Static_assert(O2N_NVN_REC_MAX - 8 <= UINT16_MAX, "size");
static FrEntry g_fr[FR_QUEUES][FR_N];

static inline FrEntry *fr_at(uint32_t qi, uint64_t rec)
{
    return &g_fr[qi][rec % FR_N];
}

/* The game's address of a record less the one in the replay's window
   (replay_list sets it): the entries keep the game's. */
static intptr_t g_rec_delta;

/* For each record. Inlined, as a call would be a good part of what a record
   costs that is taken the short way (un_short). */
static inline __attribute__((always_inline)) void fr_put(const NvnQueueHost *q, uint32_t op,
                                                         const void *pl, uint32_t size)
{
    const uint32_t qi = queue_index(q);
    if (qi >= FR_QUEUES) {
        return;
    }
    const uint64_t at = (uint64_t)((uintptr_t)pl + (uintptr_t)g_rec_delta);
    *fr_at(qi, q->records) = (FrEntry){
        .at_op = (uint64_t)op << 48 | (at & FR_ADDR_MASK),
        .size = (uint16_t)size,
        .index = (uint16_t)q->records,
        .w0 = size ? *(const uint32_t *)pl : 0,
    };
}

/* Record rec of queue qi. 0: it is not there (any more). 1: its op, its size
   and the first *kept bytes of its payload, up to cap. 2: only op and size,
   the game has written over it. */
static int fr_get(uint32_t qi, uint64_t rec, uint32_t *op, uint32_t *size, uint8_t *buf,
                  uint32_t cap, uint32_t *kept)
{
    const FrEntry *e = fr_at(qi, rec);
    if (e->index != (uint16_t)rec || !e->at_op) {
        return 0;
    }
    *op = (uint32_t)(e->at_op >> 48);
    *size = e->size;
    *kept = 0;
    /* The header {op, size with header} is still in front of it? */
    const uint64_t at = e->at_op & FR_ADDR_MASK;
    const uint32_t n = e->size < cap ? e->size : cap;
    if (at < 8 || !o2n_gate_readable(at - 8, 8ull + n)) {
        return 2;
    }
    const uint8_t *pl = (const uint8_t *)(uintptr_t)at;
    uint32_t hdr[2], w0 = 0;
    memcpy(hdr, pl - 8, sizeof(hdr));
    memcpy(&w0, pl, e->size ? sizeof(w0) : 0);
    if (hdr[0] != *op || hdr[1] != e->size + 8u || w0 != e->w0) {
        return 2;
    }
    memcpy(buf, pl, n);
    *kept = n;
    return 1;
}

/* The descriptor of a texture or image bind, as the GPU has it now in the
   pool bound to the queue. One with all words 0 is an image at address 0 to
   the GPU. The watchdog's thread comes here too, so not by tic_words, which
   keeps its last answer for the service thread. */
static void fr_desc_log(const NvnQueueHost *q, uint64_t rec, uint64_t handle)
{
    static const uint32_t k_zeros[8];
    const uint32_t id = (uint32_t)handle & 0xFFFFFu;
    const uint64_t pool = q->rs.bound.tex_pool[0], n = q->rs.bound.tex_pool[1];
    const uint32_t *const w =
        pool && id < n ? (const uint32_t *)gpu_cpu_any(pool + id * 32ull, 32) : NULL;
    char what[192];
    if (!w) {
        o2n_snprintf(what, sizeof(what), ": cannot be read (its pool: 0x%lx, %lu ids)",
                     LU(pool), LU(n));
    } else if (!memcmp(w, k_zeros, sizeof(k_zeros))) {
        o2n_snprintf(what, sizeof(what), ": nothing in it but zeros");
    } else {
        /* Width, height and depth are kept less 1. */
        o2n_snprintf(what, sizeof(what),
                     " names the image at 0x%lx: header kind %u, size %ux%ux%u, its words %08x "
                     "%08x %08x %08x %08x %08x %08x %08x",
                     LU(tic_addr(w)), w[2] >> 21 & 7u, (w[4] & 0xFFFFu) + 1, (w[5] & 0xFFFFu) + 1,
                     (w[5] >> 16 & 0x3FFFu) + 1, w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7]);
    }
    O2N_INFO("NVN fr q%u #%lu   descriptor %u%s", queue_index(q) + 1, LU(rec), id, what);
}

/* Logs record rec of q if the ring still has it. */
static void fr_line(const NvnQueueHost *q, uint64_t rec, bool writes)
{
    const uint32_t qi = queue_index(q);
    uint8_t pl[512] = {0};
    uint32_t op, size, kept;
    const int got = fr_get(qi, rec, &op, &size, pl, sizeof(pl), &kept);
    if (!got || (writes && rec_is(op, REC_LOOKS))) {
        return;
    }
    if (got == 2) {
        O2N_INFO("NVN fr q%u #%lu %s: its %u bytes are gone, as the game wrote other commands "
                 "there",
                 qi + 1, LU(rec), op_name(op), size);
        return;
    }
    char text[200];
    cap_format(text, sizeof(text), op, pl, kept);
    O2N_INFO("NVN fr q%u #%lu %s%s: %s", qi + 1, LU(rec), op_name(op),
             kept < size ? " (truncated)" : "", text);
    if (op == OP_IMAGE || op == OP_TEXTURE || op == OP_SEP_TEXTURE) {
        fr_desc_log(q, rec, ((const RecHandle *)pl)->handle);
    }
}

/* Logs the records lo to hi of queue qi that are still there, the last max
   of them; with writes without those that are REC_LOOKS. */
static void fr_dump_range(uint32_t qi, uint64_t lo, uint64_t hi, const char *why, uint32_t max,
                          bool writes)
{
    if (qi >= FR_QUEUES || lo > hi) {
        return;
    }
    const NvnQueueHost *const q = &g_nvn.queues[qi];
    const uint64_t newest = q->records;
    if (newest >= FR_N && lo <= newest - FR_N) {
        lo = newest - FR_N + 1;
    }
    lo = lo ? lo : 1; /* records count from 1 */
    hi = hi < newest ? hi : newest;
    if (hi - lo + 1 > max) {
        lo = hi - max + 1;
    }
    O2N_INFO("NVN flight recorder: queue %u records %lu-%lu (%s)%s", qi + 1, LU(lo), LU(hi), why,
             writes ? "; records that only set state left out" : "");
    for (uint64_t rec = lo; rec <= hi; rec++) {
        fr_line(q, rec, writes);
    }
}

static void fr_dump(uint32_t qi, uint64_t lo, uint64_t hi, const char *why)
{
    fr_dump_range(qi, lo, hi, why, FR_DUMP_MAX, false);
}

/* For a GPU fault, which can be some submits behind: 4096 records up to hi. */
static void fr_dump_writes(uint32_t qi, uint64_t hi, const char *why)
{
    fr_dump_range(qi, 1, hi, why, 4096, true);
}

/* --- diagnostic frames ----------------------------------------------------------------
 *
 * The pass summaries, readbacks and captures below run on some frames only,
 * with the diagnostics setting: their files can stop the game for seconds.
 * They count from the present at which the game had registered its first
 * image, which is where its 3D work starts, or from PASS_FIRST_LATEST if it
 * had none by then (a title screen can do without). */
#define PASS_FIRST_LATEST 600u
static uint64_t g_pass_first; /* 0: not yet */

/* gpu_readback (profile, off): the readbacks and the periodic frames, that
   is a readback with crops (rb-<k>.bin), the summaries, a capture without
   shadow maps and G-buffer, and a screen dump (screen-<4+k>.bmp). A 3D
   picture may be broken only in some places of the game, and the number of
   draws does not tell a scene from a menu, so there are DIAG_MAX of them,
   after the title's menus. Off, as they put thousands of texel copies into
   the game's lists, which can stop the GPU (docs/architecture.md,
   Diagnostics). */
#define DIAG_MAX 10u     /* so many frames, */
#define DIAG_EVERY 600u  /* so far apart, */
#define DIAG_FIRST 3000u /* the first so many presents after the first image */
static bool g_readback;

BOOT_OPTION(o2n_nvn_set_readback, bool, g_readback)

/* The number, from 1, of the periodic frame that begins with present n; 0:
   none does. */
static uint32_t diag_index(uint64_t n)
{
    if (!g_o2n_gfx.diagnostics || !g_readback || !g_pass_first ||
        n < g_pass_first + DIAG_FIRST) {
        return 0;
    }
    const uint64_t since = n - g_pass_first - DIAG_FIRST, k = since / DIAG_EVERY + 1;
    return since % DIAG_EVERY == 0 && k <= DIAG_MAX ? (uint32_t)k : 0;
}

/* --- pass summary (diagnostic) -----------------------------------------------------
 *
 * A line for each pass, from one bind of render targets to the next, on the
 * first PASS_QUEUES queues, and one for the frame: for PASS_FRAMES frames
 * from the first image on, and for the frames that are read back. The
 * picture probe looks at the same frames. */
#define PASS_QUEUES 4u
#define PASS_FRAMES 3u
#define PASS_MAX_LINES 400u /* a frame */
typedef struct {
    bool open;
    uint32_t ncolor;
    RecTarget color[8], depthrt;
    uint32_t tex, w, h, fmt;  /* colour 0 */
    uint32_t depth;           /* the depth texture */
    uint32_t tw, th;          /* the size of colour 0, or of the depth target if there is none */
    int32_t vw, vh;           /* the first viewport, -1: none yet */
    uint32_t draws, clears, dispatches, copies;
    uint64_t skipped0;        /* the queue's skipped draws before */
    uint32_t vp_over;         /* draws with a viewport that ends outside tw x th, */
    int32_t over_w, over_h;   /* and the farthest such end */
    uint32_t nimg, img_id[4]; /* images its dispatches had bound */
    uint32_t ntin, tin_id[4]; /* textures they and its first draw had */
} PassSum;
static PassSum g_pass[PASS_QUEUES];
static bool g_pass_on;
static uint32_t g_pass_lines, g_pass_count;

/* Whether the frame after this present is one of those. */
static bool pass_frame(uint64_t after_present)
{
    if (!g_pass_first || !g_o2n_gfx.diagnostics || after_present < g_pass_first) {
        return false;
    }
    const uint64_t since = after_present - g_pass_first;
    return since < PASS_FRAMES || since == 300 || since == 1200 || diag_index(after_present) != 0;
}

/* --- pass readback (diagnostic) ---------------------------------------------------
 *
 * With gpu_readback, on the frames 300 and 1200 presents after the first
 * image and on the periodic ones: which pass is the first to write black, or
 * nothing? At the end of each pass a grid of texels of its targets, inside
 * its first viewport, is copied to memory, and logged once the GPU is past
 * that. For a pass of one or two draws also of the textures and images it
 * used. */
#define RB_GRID 4u
#define RB_SAMPLES (RB_GRID * RB_GRID)
#define RB_STRIDE 16u /* bytes for a texel */
#define RB_MAX 192u   /* targets of a frame */
#define RB_SIZE (RB_MAX * RB_SAMPLES * RB_STRIDE)
#define RB_NONE 0xEE /* what the memory is filled with: the copy did not write there */
_Static_assert(RB_SIZE % 0x1000u == 0, "a memory block");
enum { RB_TARGET, RB_DEPTH, RB_IMAGE, RB_INPUT };
typedef struct {
    uint16_t q, pass;
    uint32_t tex, w, h, sw, sh, fmt; /* w, h: of the level; sw, sh: what was looked at */
    bool depth;
    uint8_t level;
    uint16_t layer;
    uint8_t kind; /* RB_* */
} RbEnt;
static DkMemBlock g_rb;
static bool g_rb_failed;
static uint32_t g_rb_state; /* 0 none, 1 the frame is replayed, 2 the GPU works on it */
static uint64_t g_rb_frame, g_rb_ready_at;
static RbEnt g_rb_ent[RB_MAX];
static uint32_t g_rb_n;
static bool g_rb_full; /* there were more */
static DkFence g_rb_fence[PASS_QUEUES];
static bool g_rb_fenced[PASS_QUEUES];

/* On the periodic frames also a crop, texel for texel, from the middle of the
   viewport, for as many as fit. All go to rb-<k>.bin: {"O2RB", 1, entries,
   0}, 16 words for each entry (rb_crops_write), the texels. The launcher's
   main thread writes the file (o2n/diagfile.h) from g_rbc, so while it does
   there are no new crops. */
#define RB_CROP_W 128u
#define RB_CROP_H 64u
#define RB_CROP_SIZE (3u << 20) /* a frame of 50 passes has about 2.3 MiB */
typedef struct {
    uint32_t off, size;      /* its texels in the block */
    uint32_t bpp;
    uint32_t cw, ch, x0, y0; /* its size, and where in the target it is from */
} RbCrop;
static bool g_rbc_failed, g_rbc_on;
static uint32_t g_rb_k; /* the frame's diag_index */
static uint32_t g_rbc_used;
static RbCrop g_rbc_ent[RB_MAX];
static DkMemBlock g_rbc;
/* The file on its way to the launcher's thread: its frame, the bytes of
   texels, the header with the entries, and the pieces it is written from. */
static uint64_t g_rb_df_frame;
static uint32_t g_rb_df_used;
static uint32_t g_rb_hdr[4 + RB_MAX * 16];
static O2nDiagSeg g_rb_seg[1 + RB_MAX];
static O2nDiagFile g_rb_df;
/* The block for the crops, if there is memory. On the runtime's heap: in the
   GPU arena it could lie behind a big-scratch queue, whose memory would then
   not go back with the queue. */
static void rb_crop_block(void)
{
    DkMemBlockMaker mk;
    dkMemBlockMakerDefaults(&mk, g_nvn.dev, RB_CROP_SIZE);
    mk.storage = memalign(DK_MEMBLOCK_ALIGNMENT, RB_CROP_SIZE);
    g_rbc = mk.storage ? memblock_create(&mk) : NULL;
    if (!g_rbc) {
        free(mk.storage);
        g_rbc_failed = true;
        O2N_INFO("NVN: pass readback: could not get %u MiB for the crops, so there are grids alone",
                 RB_CROP_SIZE >> 20);
    }
}

/* The frame to come is read back, if none is under way. */
static void rb_arm(uint64_t frame)
{
    if (g_rb_failed || g_rb_state) {
        return;
    }
    if (!g_rb) {
        DkMemBlockMaker mk;
        dkMemBlockMakerDefaults(&mk, g_nvn.dev, RB_SIZE);
        g_rb = memblock_create(&mk);
        g_rb_failed = !g_rb;
    }
    if (g_rb_failed) {
        ONCE("NVN: pass readback: there is no memory block for it, so none is made");
        return;
    }
    if (g_rbc_on && !g_rbc && !g_rbc_failed) {
        rb_crop_block();
    }
    memset(dkMemBlockGetCpuAddr(g_rb), RB_NONE, RB_SIZE);
    memset(g_rbc_ent, 0, sizeof(g_rbc_ent));
    memset(g_rb_fenced, 0, sizeof(g_rb_fenced));
    g_rb_frame = frame;
    g_rb_full = false;
    g_rb_n = g_rbc_used = 0;
    g_rb_state = 1; /* the frame's passes are copied */
}

static bool target_view(const RecTarget *t, DkImageView *v);

/* Copies cw x ch texels at x, y to gpu, rows without gaps. */
static void rb_copy(NvnQueueHost *q, const DkImageView *v, uint32_t x, uint32_t y, uint32_t cw,
                    uint32_t ch, DkGpuAddr gpu)
{
    const DkImageRect from = {x, y, v->layerOffset, cw, ch, 1};
    const DkCopyBuf to = {gpu, 0, 0};
    dkCmdBufCopyImageToBuffer(q->cb, v, &from, &to, 0);
}

/* The bytes of a texel, 0 for a format with blocks of more than one. */
static uint32_t texel_bytes(uint32_t format)
{
    const O2nNvnFormat *f = o2n_nvn_format(format);
    uint32_t bw = 0, bh = 0;
    const uint32_t bytes = f ? o2n_dk_format_block(f->image, &bw, &bh) : 0;
    return bw == 1 && bh == 1 ? bytes : 0;
}

/* The crop of entry g_rb_n. */
static void rb_crop(NvnQueueHost *q, const RbEnt *e, const DkImageView *v)
{
    const uint32_t bpp = texel_bytes(e->fmt);
    const uint32_t cw = e->sw < RB_CROP_W ? e->sw : RB_CROP_W;
    const uint32_t ch = e->sh < RB_CROP_H ? e->sh : RB_CROP_H;
    const uint32_t bytes = cw * ch * bpp, room = (bytes + 255) & ~255u;
    if (!bpp || g_rbc_used + room > RB_CROP_SIZE) {
        return;
    }
    const uint32_t x = (e->sw - cw) / 2, y = (e->sh - ch) / 2;
    rb_copy(q, v, x, y, cw, ch, dkMemBlockGetGpuAddr(g_rbc) + g_rbc_used);
    g_rbc_ent[g_rb_n] = (RbCrop){g_rbc_used, bytes, bpp, cw, ch, x, y};
    g_rbc_used += room;
}

/* The part of a target's side that a pass draws to: the viewport's, if it is
   one. */
static uint32_t rb_side(uint32_t side, int32_t viewport)
{
    return viewport > 0 && (uint32_t)viewport < side ? (uint32_t)viewport : side;
}

/* Entry number n for texture h of target rt, seen through v. */
static RbEnt rb_entry(const NvnTexHost *h, const RecTarget *rt, const DkImageView *v,
                      uint8_t kind)
{
    RbEnt e = {.tex = rt->tex, .fmt = h->format, .kind = kind, .depth = kind == RB_DEPTH};
    e.level = (uint8_t)v->mipLevelOffset;
    e.layer = (uint16_t)v->layerOffset;
    e.w = level_side(h->width, v->mipLevelOffset);
    e.h = level_side(h->height, v->mipLevelOffset);
    return e;
}

/* Copies from the target rt, of this kind, at the end of a pass of queue qi
   with a viewport of vw x vh. False: not possible. */
static bool rb_target(NvnQueueHost *q, uint32_t qi, uint32_t pass, const RecTarget *rt,
                      uint8_t kind, int32_t vw, int32_t vh)
{
    const NvnTexHost *const h = rt->tex ? nvn_tex_host(rt->tex) : NULL;
    const bool image = h && h->ok && !h->buffer && h->width && h->height;
    DkImageView v;
    if (!image || !target_view(rt, &v)) {
        return false;
    }
    g_rb_full |= g_rb_n == RB_MAX;
    if (g_rb_n == RB_MAX) {
        return false;
    }
    RbEnt *const e = &g_rb_ent[g_rb_n];
    *e = rb_entry(h, rt, &v, kind);
    e->q = (uint16_t)(qi + 1);
    e->pass = (uint16_t)pass;
    e->sw = rb_side(e->w, vw);
    e->sh = rb_side(e->h, vh);
    /* The middle of each of the grid's fields. */
    DkGpuAddr to = dkMemBlockGetGpuAddr(g_rb) + (DkGpuAddr)g_rb_n * RB_SAMPLES * RB_STRIDE;
    for (uint32_t row = 0; row < RB_GRID; row++) {
        for (uint32_t col = 0; col < RB_GRID; col++) {
            rb_copy(q, &v, (2 * col + 1) * e->sw / (2 * RB_GRID),
                    (2 * row + 1) * e->sh / (2 * RB_GRID), 1, 1, to);
            to += RB_STRIDE;
        }
    }
    if (g_rbc && g_rbc_on) {
        rb_crop(q, e, &v);
    }
    g_rb_n++;
    return true;
}

/* The pass p of queue qi has ended. */
static void rb_pass(uint32_t qi, const PassSum *p, uint32_t pass)
{
    NvnQueueHost *q = &g_nvn.queues[qi];
    if (g_rb_state != 1 || !(p->draws || p->nimg || p->ntin) || !q->cb) {
        return;
    }
    dkCmdBufBarrier(q->cb, DkBarrier_Full, 0);
    const uint32_t before = g_rb_n;
    for (uint32_t i = 0; i < p->ncolor && i < 8; i++) {
        rb_target(q, qi, pass, &p->color[i], RB_TARGET, p->vw, p->vh);
    }
    rb_target(q, qi, pass, &p->depthrt, RB_DEPTH, p->vw, p->vh);
    const uint32_t used = p->draws <= 2 ? p->nimg + p->ntin : 0; /* fullscreen work */
    for (uint32_t i = 0; i < used; i++) {
        const bool image = i < p->nimg;
        const NvnRegEntry *e = image ? nvn_reg_find_image(p->img_id[i])
                                     : nvn_reg_find(false, p->tin_id[i - p->nimg]);
        if (e) {
            const RecTarget rt = {e->slot, 0, e->view};
            rb_target(q, qi, pass, &rt, image ? RB_IMAGE : RB_INPUT, 0, 0);
        }
    }
    if (g_rb_n != before) {
        g_rb_fenced[qi] = true;
        dkCmdBufSignalFence(q->cb, &g_rb_fence[qi], true);
    }
}
/* The launcher's thread is through with the file. */
static void rb_crops_done(O2nDiagFile *file, bool ok)
{
    O2N_INFO("NVN rb: %s, the 1:1 crops of frame %lu (%u KiB; up to %ux%u from the middle of each "
             "first viewport): %s",
             file->path, LU(g_rb_df_frame), g_rb_df_used >> 10, RB_CROP_W, RB_CROP_H,
             ok ? "written" : "could not be written whole");
}

/* The crops of the frame read back, as a file: a header with 16 words for
   each entry, then the texels of each. */
static void rb_crops_write(void)
{
    enum { HEAD = 4, WORDS = 16 };
    _Static_assert(sizeof(g_rb_hdr) == (HEAD + RB_MAX * WORDS) * sizeof(uint32_t), "its size");
    O2nDiagFile *const d = &g_rb_df;
    const uint32_t n = g_rbc_on && g_rbc && g_rb_k ? g_rb_n : 0;
    if (!n || o2n_diagfile_busy(d)) {
        return;
    }
    const uint32_t head[HEAD] = {0x5242324fu /* "O2RB" */, 1, n, 0};
    memcpy(g_rb_hdr, head, sizeof(head));
    g_rb_seg[0] = (O2nDiagSeg){g_rb_hdr, (HEAD + (uint64_t)n * WORDS) * sizeof(uint32_t)};
    d->size = g_rb_seg[0].size;
    const uint8_t *const block = dkMemBlockGetCpuAddr(g_rbc);
    for (uint32_t i = 0; i < n; i++) {
        const RbEnt *const e = &g_rb_ent[i];
        const RbCrop *const c = &g_rbc_ent[i];
        const uint32_t w[WORDS] = {e->q, e->pass, e->tex, e->fmt, e->kind, e->level,
                                   e->layer, e->w, e->h, e->sw, e->sh, c->bpp,
                                   c->cw, c->ch, c->x0, c->y0};
        memcpy(&g_rb_hdr[HEAD + i * WORDS], w, sizeof(w));
        g_rb_seg[1 + i] = (O2nDiagSeg){block + c->off, c->size};
        d->size += c->size;
    }
    d->segs = g_rb_seg;
    d->nsegs = 1 + n;
    d->done = rb_crops_done; /* it reads the next two */
    g_rb_df_frame = g_rb_frame;
    g_rb_df_used = g_rbc_used;
    o2n_snprintf(d->path, sizeof(d->path), "%s/rb-%u.bin", o2n_log_dir(), g_rb_k);
    if (!o2n_diagfile_post(d)) {
        O2N_ERR("NVN rb: frame %lu: no %s: too many diagnostic files wait to be written",
                LU(g_rb_frame), d->path);
    }
}

static const char *rb_kind(uint8_t k)
{
    static const char *const names[] = {[RB_TARGET] = "colour", [RB_DEPTH] = "depth",
                                        [RB_IMAGE] = "image", [RB_INPUT] = "input"};
    return names[k <= RB_INPUT ? k : RB_TARGET];
}

/* The bytes a texel has in the grid at b: the smallest power of two after
   which nothing was written in any of them. */
static uint32_t rb_bpp(const volatile uint8_t *b)
{
    uint32_t used = 0; /* the bytes up to the last one that was written */
    for (uint32_t i = 0; i < RB_SAMPLES * RB_STRIDE; i++) {
        if (b[i] != RB_NONE && i % RB_STRIDE >= used) {
            used = i % RB_STRIDE + 1;
        }
    }
    uint32_t bpp = 1;
    while (bpp < used) {
        bpp *= 2;
    }
    return bpp;
}

static bool rb_same(const volatile uint8_t *a, const volatile uint8_t *b, uint32_t n)
{
    while (n && a[n - 1] == b[n - 1]) {
        n--;
    }
    return !n;
}

static void rb_log(const RbEnt *e, const volatile uint8_t *grid)
{
    static const uint8_t zeros[RB_STRIDE];
    bool any = false;
    for (uint32_t i = 0; i < RB_SAMPLES * RB_STRIDE && !any; i++) {
        any = grid[i] != RB_NONE;
    }
    if (!any) {
        O2N_INFO("NVN rb q%u pass %u %s tex %u (level %u layer %u, %ux%u fmt 0x%x): not "
                 "copied",
                 e->q, e->pass, rb_kind(e->kind), e->tex, e->level, e->layer, e->w, e->h, e->fmt);
        return;
    }
    const uint32_t bpp = rb_bpp(grid), show = bpp < 8 ? bpp : 8;
    const volatile uint8_t *value[3]; /* the first 3 different texels */
    uint32_t nvalue = 0, zero = 0;
    bool over = false;
    for (const volatile uint8_t *t = grid; t < grid + RB_SAMPLES * RB_STRIDE; t += RB_STRIDE) {
        zero += rb_same(t, zeros, bpp);
        uint32_t k = 0;
        while (k < nvalue && !rb_same(t, value[k], bpp)) {
            k++;
        }
        if (k < nvalue) {
            continue;
        }
        if (nvalue < 3) {
            value[nvalue++] = t;
        } else {
            over = true;
        }
    }
    char hex[3][40];
    for (uint32_t k = 0; k < 3; k++) {
        CapText s = {hex[k], sizeof(hex[k]), 0};
        hex[k][0] = 0;
        for (uint32_t j = 0; k < nvalue && j < show; j++) {
            cap_text_add(&s, "%02x", value[k][j]);
        }
    }
    O2N_INFO("NVN rb q%u pass %u %s tex %u (level %u layer %u, %ux%u fmt 0x%x, in %ux%u): "
             "%u B/texel; %u of %u zero; %s%u distinct: %s %s %s",
             e->q, e->pass, rb_kind(e->kind), e->tex, e->level, e->layer, e->w, e->h, e->fmt,
             e->sw, e->sh, bpp, zero, RB_SAMPLES, over ? "over " : "", nvalue, hex[0], hex[1],
             hex[2]);
}

/* At present n: logs the frame if the GPU is done with it, or after 120
   presents what there is. */
static void rb_read(uint64_t n)
{
    if (g_rb_state != 2 || n < g_rb_ready_at) {
        return;
    }
    uint32_t i = 0;
    while (i < PASS_QUEUES &&
           (!g_rb_fenced[i] || dkFenceWait(&g_rb_fence[i], 0) == DkResult_Success)) {
        i++;
    }
    const bool late = i < PASS_QUEUES;
    if (late && n < g_rb_ready_at + 120) {
        return;
    }
    if (late) {
        O2N_INFO("NVN rb: 120 presents later queue %u is still not through with the readback of "
                 "frame %lu; here is what was copied",
                 i + 1, LU(g_rb_frame));
    }
    g_rb_state = 0;
    O2N_INFO("NVN rb: frame %lu: the raw texels of %u target(s) at the end of their passes, a "
             "%ux%u grid inside the first viewport%s",
             LU(g_rb_frame), g_rb_n, RB_GRID, RB_GRID,
             g_rb_full ? "; there was no room for all targets" : "");
    const volatile uint8_t *grids = dkMemBlockGetCpuAddr(g_rb);
    for (uint32_t k = 0; k < g_rb_n; k++) {
        rb_log(&g_rb_ent[k], grids + k * RB_SAMPLES * RB_STRIDE);
    }
    rb_crops_write();
}
