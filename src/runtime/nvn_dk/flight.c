/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* The flight recorder: what the first DIAG_QUEUES queues replayed last, for the
   report about a dead GPU channel, the one about a stall, and the
   destination-alpha capture. To keep it cheap, an entry is only the address
   of the record in the game's command memory, and the contents are fetched
   for the printout; by then the game may have written over them, in which
   case they are left out. The printouts are info lines, so without those in
   the log nothing is recorded (RX_FR). Written on the service thread; the
   watchdog's reads without a lock, so it copies an entry before it looks. */
#define FR_N 32768u         /* a power of two; the GPU can be ten lists behind, 17600 records */
#define FR_FAULT_MAX 24000u /* the most a report lists of what the GPU had not finished */
typedef struct {
    uint64_t at : 48; /* the payload's address; 0: free */
    uint64_t op : 16;
    uint16_t size;    /* of the payload */
    uint16_t index;   /* the low bits of the record's number */
    uint32_t w0;      /* the payload's first word, 0 without a payload */
} FrEntry;
_Static_assert(sizeof(FrEntry) == 16, "4 in a cache line: more of them slows all records");
_Static_assert(O2N_NVN_REC_MAX - 8 <= UINT16_MAX, "size");
/* Not on a heap, which may be what is broken. */
static struct {
    FrEntry ring[FR_N];
} g_flight[DIAG_QUEUES];
/* What the record in replay lies further on in the game's memory than the copy
   its handler reads; 0: it is read in place (o2n_nvn_cmd_walk_win_inline). */
static intptr_t g_rec_delta;

/* Where record rec of queue qi has its entry; NULL if that queue has none. */
static inline FrEntry *fr_slot(uint32_t qi, uint64_t rec)
{
    return qi < DIAG_QUEUES ? &g_flight[qi].ring[rec % FR_N] : NULL;
}

/* For each record, the newest of q. Inlined, as a call would be a good part
   of what a record costs that is taken the short way (un_short). */
static inline __attribute__((always_inline)) void fr_note(const NvnQueueHost *q, uint32_t op,
                                                          const void *pl, uint32_t size)
{
    FrEntry *const e = fr_slot(queue_index(q), q->records);
    if (e) {
        /* pl may be in the copy window; the entry names the game's memory. */
        *e = (FrEntry){
            .at = (uint64_t)((uintptr_t)pl + (uintptr_t)g_rec_delta),
            .op = op,
            .size = (uint16_t)size,
            .index = (uint16_t)q->records,
            .w0 = size ? *(const uint32_t *)pl : 0,
        };
    }
}

/* A copy of the entry of record rec of queue qi. False: there is none, or it
   is another record's by now. */
static bool fr_find(uint32_t qi, uint64_t rec, FrEntry *e)
{
    const FrEntry *const slot = fr_slot(qi, rec);
    if (!slot) {
        return false;
    }
    *e = *slot;
    return e->at && e->index == (uint16_t)rec;
}

/* The first bytes of a payload, as many as are looked at. */
typedef struct {
    _Alignas(8) uint8_t bytes[512];
} FrPayload;

/* Fetches a record's payload from the game's memory; rec->size is what is in
   pl. False: the game has written over it, or its memory is gone. */
static bool fr_fetch(const FrEntry *e, FrPayload *pl, CapRec *rec)
{
    struct {
        uint32_t op, size;
    } head; /* in front of a payload; the size is with this head */
    const uint32_t n = e->size < sizeof(pl->bytes) ? e->size : sizeof(pl->bytes);
    memset(pl, 0, sizeof(*pl));
    *rec = (CapRec){pl->bytes, e->op, n};
    if (e->at < sizeof(head) || !o2n_gate_readable(e->at - sizeof(head), sizeof(head) + n)) {
        return false;
    }
    const uint8_t *const from = (const uint8_t *)(uintptr_t)e->at;
    memcpy(&head, from - sizeof(head), sizeof(head));
    memcpy(pl->bytes, from, n);
    uint32_t w0;
    memcpy(&w0, pl->bytes, sizeof(w0));
    return head.op == e->op && head.size == e->size + sizeof(head) && w0 == e->w0;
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

/* Records of a queue, by number. */
typedef struct {
    uint64_t first, last;
    bool work; /* without those that are REC_LOOKS */
} FrRange;

/* The last 4096 of a range: for reports that can be some submits behind. */
static FrRange fr_newest(uint64_t first, uint64_t last, bool work)
{
    const uint64_t most = 4096, from = last >= most ? last - most + 1 : 1;
    return (FrRange){from > first ? from : first, last, work};
}

/* Logs a record that the ring still has. */
static void fr_line(const NvnQueueHost *q, uint64_t rec, const FrEntry *e)
{
    const uint32_t qn = queue_index(q) + 1;
    FrPayload pl;
    CapRec r;
    if (!fr_fetch(e, &pl, &r)) {
        O2N_INFO("NVN fr q%u #%lu %s: its %u bytes are gone, as the game wrote other commands "
                 "there",
                 qn, LU(rec), op_name(e->op), e->size);
        return;
    }
    char text[200];
    rec_text(text, sizeof(text), &r);
    O2N_INFO("NVN fr q%u #%lu %s%s: %s", qn, LU(rec), op_name(r.op),
             r.size < e->size ? " (truncated)" : "", text);
    if (r.op == OP_IMAGE || r.op == OP_TEXTURE || r.op == OP_SEP_TEXTURE) {
        fr_desc_log(q, rec, ((const RecHandle *)r.pl)->handle);
    }
}

/* Logs the records of a range that queue qi's ring still has. */
static void fr_dump(uint32_t qi, FrRange r, const char *why)
{
    if (qi >= DIAG_QUEUES || r.first > r.last) {
        return;
    }
    const NvnQueueHost *const q = &g_nvn.queues[qi];
    const uint64_t newest = q->records;
    const uint64_t oldest = newest >= FR_N ? newest - FR_N + 1 : 1; /* they count from 1 */
    r.last = r.last < newest ? r.last : newest;
    /* With none of the range left, the line keeps the numbers asked for: cut to
       the ring, the range would be longer than 2^63 records. */
    if (r.first < oldest && oldest <= r.last) {
        r.first = oldest;
    }
    O2N_INFO("NVN flight recorder: queue %u records %lu-%lu (%s)%s", qi + 1, LU(r.first),
             LU(r.last), why, r.work ? "; records that only set state left out" : "");
    for (uint64_t rec = r.first; rec <= r.last; rec++) {
        FrEntry e;
        if (fr_find(qi, rec, &e) && !(r.work && rec_is(e.op, REC_LOOKS))) {
            fr_line(q, rec, &e);
        }
    }
}

/* Which frames the diagnostics look at. Pass summaries, readbacks and
   captures run on some frames only, with the diagnostics setting: their files
   can stop the game for seconds. The frames count from the present at which
   the game had registered its first image, which is where its 3D work starts,
   or from DIAG_BASE_LATEST if it had none by then (a title screen can do
   without).
     gpu_readback (profile, off) is for the readbacks and the periodic frames,
   that is a readback with crops (rb-<k>.bin), the summaries, a capture without
   shadow maps and G-buffer, and a screen dump (screen-<4+k>.bmp). A 3D
   picture may be broken only in some places of the game, and the number of
   draws does not tell a scene from a menu, so there are DIAG_MAX of them,
   after the title's menus. Off, as they put thousands of texel copies into
   the game's lists, which can stop the GPU. */
#define DIAG_BASE_LATEST 600u
#define DIAG_SUMMARIES 3u /* frames from the base on that have one */
#define DIAG_FIRST 3000   /* the periodic frames: the first so many presents after the base, */
#define DIAG_EVERY 600    /* then one each so many, */
#define DIAG_MAX 10       /* so many of them */
static struct {
    uint64_t base; /* 0: not yet */
    bool readback;
} g_diag;

BOOT_OPTION(o2n_nvn_set_readback, bool, g_diag.readback)

/* Presents from the base to the n-th; -1: it is not known yet, n is before
   it, or there are no diagnostics. */
static int64_t diag_since(uint64_t n)
{
    const bool counts = g_o2n_gfx.diagnostics && g_diag.base && n >= g_diag.base;
    return counts ? (int64_t)(n - g_diag.base) : -1;
}

/* What is done with the frame after a present. */
typedef struct {
    uint32_t periodic; /* the periodic frame's number from 1, 0 for others */
    bool summary, readback;
} DiagPlan;

static DiagPlan diag_plan(uint64_t n)
{
    const int64_t since = diag_since(n), late = since - DIAG_FIRST;
    DiagPlan p = {0};
    if (g_diag.readback && late >= 0 && late % DIAG_EVERY == 0 && late < DIAG_MAX * DIAG_EVERY) {
        p.periodic = (uint32_t)(late / DIAG_EVERY) + 1;
    }
    const bool chosen = p.periodic || since == 300 || since == 1200;
    p.summary = chosen || (since >= 0 && since < DIAG_SUMMARIES);
    p.readback = chosen && g_diag.readback;
    return p;
}

/* The pass summary: a line for each pass, from one bind of render targets to
   the next, on the first DIAG_QUEUES queues, and one for the frame. The
   picture probe looks at the same frames. */
#define PASS_MAX_LINES 400u /* a frame */
typedef struct {
    bool open;
    RecRenderTargets rt; /* none for work before the frame's first bind */
    uint32_t w, h, fmt;  /* of colour 0 */
    uint32_t tw, th;     /* the size of colour 0, or of the depth target if there is none */
    int32_t view[2];     /* width and height of the first viewport, -1: none yet */
    struct {
        uint32_t n;
        uint32_t past;           /* with a viewport that ends outside tw x th, */
        int32_t right, bottom;   /* and the farthest such end */
        uint64_t skipped_before; /* the queue's count at the start */
    } draws;
    uint32_t dispatches;
    uint32_t clears;
    uint32_t copies;
    uint32_t nimg, img_id[4]; /* images its dispatches had bound */
    uint32_t ntin, tin_id[4]; /* textures they and its first draw had */
} PassSum;
static struct {
    bool on;         /* the frame that is replayed has one */
    uint32_t passes; /* ended in it, logged or not */
    PassSum of[DIAG_QUEUES];
} g_pass_sum;

/* The readback: which pass is the first to write black, or nothing? At the
   end of each pass a grid of texels of its targets, inside its first
   viewport, is copied to memory, and logged once the GPU is past that. For a
   pass of one or two draws also of the textures and images it used. 4 by 4
   are enough to tell black, one colour and a picture apart. */
#define RB_GRID 4u
#define RB_STRIDE 16u /* bytes for a texel, as many as the largest has */
#define RB_MAX 192u   /* targets of a frame */
#define RB_NONE 0xEE  /* what the memory is filled with: the copy did not write there */
typedef struct {
    uint8_t texel[RB_GRID * RB_GRID][RB_STRIDE];
} RbGrid;
_Static_assert(RB_MAX * sizeof(RbGrid) % DK_MEMBLOCK_ALIGNMENT == 0, "a memory block");
enum { RB_TARGET, RB_DEPTH, RB_IMAGE, RB_INPUT };

/* A target that was read, as it is in the file too. */
typedef struct {
    uint32_t q; /* from 1 */
    uint32_t pass, tex, fmt;
    uint32_t kind; /* RB_* */
    uint32_t level, layer;
    uint32_t w, h, sw, sh; /* w, h: of the level; sw, sh: what was looked at */
    /* On the periodic frames also a crop, texel for texel, from the middle of
       the viewport: bytes a texel, its size, and where it is from. All 0 for
       an entry without. */
    uint32_t bpp, cw, ch, x0, y0;
} RbEnt;
_Static_assert(sizeof(RbEnt) == 16 * sizeof(uint32_t), "rb-<k>.bin");

/* Enough of a crop to see a pattern. A frame of 50 passes has about 2.3 MiB
   of them. */
#define RB_CROP_W 128u
#define RB_CROP_H 64u
#define RB_CROP_SIZE (3u << 20)

enum { RB_IDLE, RB_RECORDS /* the frame is replayed */, RB_ON_GPU };
static struct {
    uint32_t state;
    uint64_t frame, due; /* due: the present from which on it is looked at */
    DkMemBlock block;    /* RB_MAX grids */
    bool failed;         /* no block: not tried again */
    uint32_t n;
    RbEnt ent[RB_MAX];
    bool full; /* there were more */
    DkFence fence[DIAG_QUEUES];
    bool fenced[DIAG_QUEUES];
    struct {
        DkMemBlock block;
        bool failed;
        uint32_t file; /* the number in the file's name; 0: this frame has no crops */
        uint32_t used; /* bytes of the block */
    } crops;
} g_rb;

/* rb-<k>.bin: this head with n entries, then the texels of their crops. The
   launcher's main thread writes it from here and from the block
   (o2n/diagfile.h), so while it does there are no new crops, and what it
   tells at the end is kept apart from the readback that may run by then. */
static struct {
    O2nDiagFile file;
    struct {
        uint32_t magic, version, n, zero;
        RbEnt ent[RB_MAX];
    } head;
    O2nDiagSeg seg[1 + RB_MAX];
    uint64_t frame;
    uint32_t bytes;
} g_rb_out;

/* A block on the runtime's heap, NULL if there is no memory: in the GPU arena
   it could lie behind a big-scratch queue, whose memory would then not go
   back with the queue. */
static DkMemBlock heap_block(uint32_t size)
{
    DkMemBlockMaker mk;
    dkMemBlockMakerDefaults(&mk, g_nvn.dev, size);
    mk.storage = memalign(DK_MEMBLOCK_ALIGNMENT, size);
    const DkMemBlock block = mk.storage ? memblock_create(&mk) : NULL;
    if (!block) {
        free(mk.storage);
    }
    return block;
}

/* Frees and forgets one. While the launcher's thread still writes a file from
   it, it is given up instead. */
static void heap_block_drop(DkMemBlock *block, const O2nDiagFile *file)
{
    if (*block && !o2n_diagfile_busy(file)) {
        void *const heap = dkMemBlockGetCpuAddr(*block);
        dkMemBlockDestroy(*block);
        free(heap);
    }
    *block = NULL;
}

/* The device goes, and all that was made on it. */
static void rb_drop(void)
{
    block_free(&g_rb.block);
    heap_block_drop(&g_rb.crops.block, &g_rb_out.file);
    g_rb.failed = g_rb.crops.failed = false;
    g_rb.state = RB_IDLE;
    memset(g_rb.fenced, 0, sizeof(g_rb.fenced));
}

/* The memory of a readback. False: there is none, and it is not tried again. */
static bool rb_memory(void)
{
    if (!g_rb.block && !g_rb.failed) {
        DkMemBlockMaker mk;
        dkMemBlockMakerDefaults(&mk, g_nvn.dev, RB_MAX * sizeof(RbGrid));
        g_rb.block = memblock_create(&mk);
        g_rb.failed = !g_rb.block;
        if (g_rb.failed) {
            ONCE("NVN: pass readback: there is no memory block for it, so none is made");
        }
    }
    return g_rb.block != NULL;
}

/* Frame `frame`, which begins now, is read back, unless one is under way.
   periodic: its DiagPlan's, which gives it crops. */
static void rb_begin(uint64_t frame, uint32_t periodic)
{
    if (g_rb.state != RB_IDLE || !rb_memory()) {
        return;
    }
    if (periodic && !g_rb.crops.block && !g_rb.crops.failed) {
        g_rb.crops.block = heap_block(RB_CROP_SIZE);
        g_rb.crops.failed = !g_rb.crops.block;
        if (g_rb.crops.failed) {
            O2N_INFO("NVN: pass readback: could not get %u MiB for the crops, so there are grids "
                     "alone",
                     RB_CROP_SIZE >> 20);
        }
    }
    memset(dkMemBlockGetCpuAddr(g_rb.block), RB_NONE, RB_MAX * sizeof(RbGrid));
    memset(g_rb.fenced, 0, sizeof(g_rb.fenced));
    g_rb.crops.file = g_rb.crops.block ? periodic : 0;
    g_rb.crops.used = 0;
    g_rb.frame = frame;
    g_rb.n = 0;
    g_rb.full = false;
    g_rb.state = RB_RECORDS;
}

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

static uint32_t rb_crop_bytes(const RbEnt *e)
{
    return e->cw * e->ch * e->bpp;
}

/* From one crop to the next in the block. */
static uint32_t rb_crop_step(uint32_t bytes)
{
    return (bytes + 255) & ~255u;
}

/* The crop of a new entry, if it has room. */
static void rb_crop(NvnQueueHost *q, RbEnt *e, const DkImageView *v)
{
    RbEnt with = *e;
    with.bpp = texel_bytes(e->fmt);
    with.cw = e->sw < RB_CROP_W ? e->sw : RB_CROP_W;
    with.ch = e->sh < RB_CROP_H ? e->sh : RB_CROP_H;
    with.x0 = (e->sw - with.cw) / 2;
    with.y0 = (e->sh - with.ch) / 2;
    const uint32_t end = g_rb.crops.used + rb_crop_step(rb_crop_bytes(&with));
    if (with.bpp && end <= RB_CROP_SIZE) {
        rb_copy(q, v, with.x0, with.y0, with.cw, with.ch,
                dkMemBlockGetGpuAddr(g_rb.crops.block) + g_rb.crops.used);
        g_rb.crops.used = end;
        *e = with;
    }
}

/* The part of a target's side that a pass draws to: the viewport's, if it is
   one. */
static uint32_t rb_side(uint32_t side, int32_t viewport)
{
    return viewport > 0 && (uint32_t)viewport < side ? (uint32_t)viewport : side;
}

/* Copies from the target rt, if it has an image and there is a place left. e:
   the queue, pass and kind. view: the size of the pass's viewport, NULL for
   all of the level. */
static void rb_take(NvnQueueHost *q, RbEnt e, const RecTarget *rt, const int32_t *view)
{
    const NvnTexHost *const h = rt->tex ? nvn_tex_host(rt->tex) : NULL;
    const bool image = h && h->ok && !h->buffer && h->width && h->height;
    DkImageView v;
    if (!image || !target_view(rt, &v)) {
        return;
    }
    if (g_rb.n == RB_MAX) {
        g_rb.full = true;
        return;
    }
    e.tex = rt->tex;
    e.fmt = h->format;
    e.level = v.mipLevelOffset;
    e.layer = v.layerOffset;
    e.w = level_side(h->width, e.level);
    e.h = level_side(h->height, e.level);
    e.sw = view ? rb_side(e.w, view[0]) : e.w;
    e.sh = view ? rb_side(e.h, view[1]) : e.h;
    /* The middle of each of the grid's fields. */
    const DkGpuAddr grid = dkMemBlockGetGpuAddr(g_rb.block) + g_rb.n * sizeof(RbGrid);
    for (uint32_t i = 0; i < RB_GRID * RB_GRID; i++) {
        const uint32_t col = i % RB_GRID, row = i / RB_GRID;
        rb_copy(q, &v, (2 * col + 1) * e.sw / (2 * RB_GRID), (2 * row + 1) * e.sh / (2 * RB_GRID),
                1, 1, grid + i * RB_STRIDE);
    }
    if (g_rb.crops.file) {
        rb_crop(q, &e, &v);
    }
    g_rb.ent[g_rb.n++] = e;
}

/* The number-th pass of the frame, p, has ended on q. */
static void rb_pass(NvnQueueHost *q, const PassSum *p, uint32_t number)
{
    const bool worked = p->draws.n || p->nimg || p->ntin;
    if (g_rb.state != RB_RECORDS || !worked || !q->cb) {
        return;
    }
    const uint32_t before = g_rb.n, qi = queue_index(q);
    const uint32_t ncolor = p->rt.ncolor < 8 ? p->rt.ncolor : 8;
    RbEnt e = {.q = qi + 1, .pass = number, .kind = RB_TARGET};
    dkCmdBufBarrier(q->cb, DkBarrier_Full, 0);
    for (const RecTarget *t = p->rt.color; t < p->rt.color + ncolor; t++) {
        rb_take(q, e, t, p->view);
    }
    e.kind = RB_DEPTH;
    rb_take(q, e, &p->rt.depth, p->view);
    const uint32_t used = p->draws.n <= 2 ? p->nimg + p->ntin : 0; /* fullscreen work */
    for (uint32_t i = 0; i < used; i++) {
        const bool image = i < p->nimg;
        const NvnRegEntry *reg = image ? nvn_reg_find_image(p->img_id[i])
                                       : nvn_reg_find(false, p->tin_id[i - p->nimg]);
        if (reg) {
            const RecTarget rt = {reg->slot, 0, reg->view};
            e.kind = image ? RB_IMAGE : RB_INPUT;
            rb_take(q, e, &rt, NULL);
        }
    }
    if (g_rb.n != before) {
        g_rb.fenced[qi] = true;
        dkCmdBufSignalFence(q->cb, &g_rb.fence[qi], true);
    }
}

/* The launcher's thread is through with the file. */
static void rb_crops_done(O2nDiagFile *file, bool ok)
{
    O2N_INFO("NVN rb: %s, the 1:1 crops of frame %lu (%u KiB; up to %ux%u from the middle of each "
             "first viewport): %s",
             file->path, LU(g_rb_out.frame), g_rb_out.bytes >> 10, RB_CROP_W, RB_CROP_H,
             ok ? "written" : "could not be written whole");
}

/* Sends the crops of the frame read back on their way to the card. */
static void rb_crops_send(void)
{
    O2nDiagFile *const d = &g_rb_out.file;
    const uint32_t n = g_rb.crops.file ? g_rb.n : 0;
    if (!n || o2n_diagfile_busy(d)) {
        return;
    }
    g_rb_out.frame = g_rb.frame;
    g_rb_out.bytes = g_rb.crops.used;
    g_rb_out.head.magic = 0x5242324fu; /* "O2RB" */
    g_rb_out.head.version = 1;
    g_rb_out.head.n = n;
    memcpy(g_rb_out.head.ent, g_rb.ent, n * sizeof(RbEnt));
    g_rb_out.seg[0] = (O2nDiagSeg){&g_rb_out.head,
                                   offsetof(__typeof__(g_rb_out.head), ent) + n * sizeof(RbEnt)};
    uint64_t size = g_rb_out.seg[0].size;
    const uint8_t *texels = dkMemBlockGetCpuAddr(g_rb.crops.block);
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t bytes = rb_crop_bytes(&g_rb.ent[i]);
        g_rb_out.seg[1 + i] = (O2nDiagSeg){texels, bytes};
        texels += rb_crop_step(bytes);
        size += bytes;
    }
    d->segs = g_rb_out.seg;
    d->nsegs = 1 + n;
    d->size = size;
    d->done = rb_crops_done;
    o2n_snprintf(d->path, sizeof(d->path), "%s/rb-%u.bin", o2n_log_dir(), g_rb.crops.file);
    if (!o2n_diagfile_post(d)) {
        O2N_ERR("NVN rb: frame %lu: no %s: too many diagnostic files wait to be written",
                LU(g_rb.frame), d->path);
    }
}

static const char *rb_kind(uint32_t kind)
{
    switch (kind) {
    case RB_DEPTH:
        return "depth";
    case RB_IMAGE:
        return "image";
    case RB_INPUT:
        return "input";
    default:
        return "colour";
    }
}

/* The bytes a texel has in the grid at b: the smallest power of two after
   which nothing was written in any of them. */
static uint32_t rb_bpp(const volatile uint8_t *b)
{
    uint32_t used = 0; /* the bytes up to the last one that was written */
    for (uint32_t i = 0; i < sizeof(RbGrid); i++) {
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
    for (uint32_t i = 0; i < sizeof(RbGrid) && !any; i++) {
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
    for (const volatile uint8_t *t = grid; t < grid + sizeof(RbGrid); t += RB_STRIDE) {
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
             e->sw, e->sh, bpp, zero, RB_GRID * RB_GRID, over ? "over " : "", nvalue, hex[0],
             hex[1], hex[2]);
}

/* At present n: the readback that waits for the GPU is logged once that is
   done with it, or 120 presents later, what there is then. */
static void rb_poll(uint64_t n)
{
    if (g_rb.state != RB_ON_GPU || n < g_rb.due) {
        return;
    }
    uint32_t behind = 0; /* the first queue that is, DIAG_QUEUES: none */
    while (behind < DIAG_QUEUES && (!g_rb.fenced[behind] ||
                                    dkFenceWait(&g_rb.fence[behind], 0) == DkResult_Success)) {
        behind++;
    }
    if (behind < DIAG_QUEUES) {
        if (n < g_rb.due + 120) {
            return;
        }
        O2N_INFO("NVN rb: 120 presents later queue %u is still not through with the readback of "
                 "frame %lu; here is what was copied",
                 behind + 1, LU(g_rb.frame));
    }
    g_rb.state = RB_IDLE;
    O2N_INFO("NVN rb: frame %lu: the raw texels of %u target(s) at the end of their passes, a "
             "%ux%u grid inside the first viewport%s",
             LU(g_rb.frame), g_rb.n, RB_GRID, RB_GRID,
             g_rb.full ? "; there was no room for all targets" : "");
    const RbGrid *const grids = dkMemBlockGetCpuAddr(g_rb.block);
    for (uint32_t i = 0; i < g_rb.n; i++) {
        rb_log(&g_rb.ent[i], grids[i].texel[0]);
    }
    rb_crops_send();
}
