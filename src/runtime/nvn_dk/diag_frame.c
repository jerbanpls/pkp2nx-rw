/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* --- the passes of a diagnostic frame ----------------------------------------------- */

static void pass_log(uint32_t qi, const PassSum *p)
{
    char past[96] = "";
    if (p->vp_over) {
        snprintf(past, sizeof(past),
                 "; in %u draws the viewport was larger than the target of %ux%u (at most %dx%d)",
                 p->vp_over, p->tw, p->th, p->over_w, p->over_h);
    }
    O2N_INFO("NVN pass q%u: %u draws (%lu skipped), %u dispatches, %u clears, %u copies; tex %u "
             "(%ux%u fmt 0x%x, first of %u colour), depth tex %u, viewport %dx%d%s",
             qi + 1, p->draws, LU(g_nvn.queues[qi].skipped_draws - p->skipped0), p->dispatches,
             p->clears, p->copies, p->tex, p->w, p->h, p->fmt, p->ncolor, p->depth, p->vw, p->vh,
             past);
}

/* Ends queue qi's pass. It counts, and may be read back, without a line too. */
static void pass_flush(uint32_t qi)
{
    PassSum *const p = &g_pass[qi];
    if (!p->open) {
        return;
    }
    p->open = false;
    rb_pass(qi, p, g_pass_count++);
    if (g_pass_lines++ < PASS_MAX_LINES) {
        pass_log(qi, p);
    }
}

/* A pass with the targets r, or none: work before the frame's first bind. */
static void pass_begin(PassSum *p, const NvnQueueHost *q, const RecRenderTargets *r)
{
    memset(p, 0, sizeof(*p));
    p->open = true;
    p->vw = p->vh = -1;
    p->skipped0 = q->skipped_draws;
    if (!r) {
        return;
    }
    p->ncolor = r->ncolor;
    memcpy(p->color, r->color, (r->ncolor < 8 ? r->ncolor : 8) * sizeof(p->color[0]));
    p->depthrt = r->depth;
    p->depth = r->depth.tex;
    p->tex = r->ncolor ? r->color[0].tex : 0;
    const NvnTexHost *t = nvn_tex_host(p->tex);
    if (t) {
        p->w = t->width;
        p->h = t->height;
        p->fmt = t->format;
    }
    t = r->ncolor ? t : nvn_tex_host(p->depth);
    if (t) {
        p->tw = t->width;
        p->th = t->height;
    }
}

/* Adds the ids of n handles to a list of 4 different ones. */
static void pass_ids(uint32_t ids[4], uint32_t *count, const uint64_t *handles, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t id = (uint32_t)handles[i] & 0xFFFFFu;
        uint32_t k = 0;
        while (k < *count && ids[k] != id) {
            k++;
        }
        if (id && k == *count && k < 4) {
            ids[k] = id;
            ++*count;
        }
    }
}

static void pass_draw(PassSum *p, const NvnReplayState *rs)
{
    if (!p->draws++) {
        pass_ids(p->tin_id, &p->ntin, rs->bound.tex[1], 1); /* of the fragment stage */
    }
    if (!p->tw || !p->th) {
        return;
    }
    /* The GPU cuts a viewport off at the target, it does not scale it: what
       is drawn there is too large and in the wrong place. */
    const DkViewport *v = &rs->view.port[0];
    const int32_t right = (int32_t)(v->x + v->width + 0.5f);
    const int32_t bottom = (int32_t)(v->y + v->height + 0.5f);
    if (right <= (int32_t)p->tw && bottom <= (int32_t)p->th) {
        return;
    }
    p->vp_over++;
    if (right * bottom > p->over_w * p->over_h) {
        p->over_w = right;
        p->over_h = bottom;
    }
}

/* For each record of such a frame. */
static void pass_note(const NvnQueueHost *q, uint32_t op, const void *pl)
{
    const uint32_t qi = queue_index(q);
    if (qi >= PASS_QUEUES) {
        return;
    }
    PassSum *const p = &g_pass[qi];
    const bool begins = op == OP_RENDER_TARGETS;
    if (begins) {
        pass_flush(qi);
    }
    if (begins || !p->open) {
        pass_begin(p, q, begins ? pl : NULL);
    }
    switch (op) {
    case OP_COPY_B2T: case OP_COPY_BUF: case OP_COPY_T2B: case OP_COPY_T2T:
    case OP_CLEAR_BUF: case OP_RESOLVE:
        p->copies++;
        break;
    case OP_CLEAR_COLOR: case OP_CLEAR_DS: case OP_CLEAR_TEX:
        p->clears++;
        break;
    case OP_DISPATCH: case OP_DISPATCH_INDIRECT:
        pass_ids(p->img_id, &p->nimg, q->rs.bound.img[5], 2); /* of the compute stage */
        pass_ids(p->tin_id, &p->ntin, q->rs.bound.tex[5], 2);
        p->dispatches++;
        break;
    case OP_DRAW: case OP_DRAW_IDX: case OP_DRAW_INDIRECT: case OP_DRAW_IDX_INDIRECT:
        pass_draw(p, &q->rs);
        break;
    case OP_VIEWPORTS: {
        const RecFloats *r = pl;
        const bool first = r->n && !r->first && p->vw < 0;
        if (first) {
            p->vh = (int32_t)r->v[3];
            p->vw = (int32_t)r->v[2];
        }
        break;
    }
    }
}

/* The summaries start with what is replayed now. */
static void pass_start(void)
{
    g_pass_on = true;
    g_pass_lines = g_pass_count = 0;
    memset(g_pass, 0, sizeof(g_pass));
}

/* The frame with summaries that present n ends. The queues' last passes are
   submitted by now, so a readback finds no place left to copy from them, and
   waits for the GPU from here. (The present probe reads the picture they
   made.) */
static void pass_frame_end(uint64_t n)
{
    if (g_rb_state == 1) {
        g_rb_state = 2;
        g_rb_ready_at = n + 2;
    }
    for (uint32_t qi = 0; qi < PASS_QUEUES; qi++) {
        pass_flush(qi);
    }
    const uint32_t unlogged = g_pass_lines > PASS_MAX_LINES ? g_pass_lines - PASS_MAX_LINES : 0;
    O2N_INFO("NVN pass: frame %lu ends: %u passes (%u not logged)", LU(n), g_pass_count, unlogged);
}

/* The readback of the frame after present n, if that is one of those. */
static void pass_readback(uint64_t n)
{
    const uint64_t since = n - g_pass_first;
    const uint32_t periodic = diag_index(n);
    if (!periodic && since != 300 && since != 1200) {
        return;
    }
    /* Only a periodic one has crops, and those need their file. */
    const bool file_free = !periodic || !o2n_diagfile_busy(&g_rb_df);
    g_rb_k = periodic;
    g_rbc_on = periodic && file_free;
    if (!file_free) {
        ONCE("NVN rb: a readback has no crops: the rb file before it is not written yet");
    }
    rb_arm(n + 1);
}

/* Without an image registered by present PASS_FIRST_LATEST, the diagnostic
   frames are counted from there. */
static void pass_first_late(uint64_t n)
{
    if (g_pass_first || n < PASS_FIRST_LATEST) {
        return;
    }
    g_pass_first = n;
    if (g_o2n_gfx.diagnostics) {
        O2N_INFO("NVN pass: at present %lu no image is registered yet: the diagnostic frames "
                 "are counted from here (readbacks %u presents on%s)",
                 LU(n), DIAG_FIRST, g_readback ? "" : "; off without gpu_readback");
    }
}

/* At each present of the game, its n-th. */
static void pass_present(uint64_t n)
{
    g_presents_seen = n;
    pass_first_late(n);
    if (g_pass_on) {
        pass_frame_end(n);
    }
    rb_read(n);
    g_pass_on = pass_frame(n);
    if (g_pass_on) {
        pass_start();
        O2N_INFO("NVN pass: from here on, the passes of frame %lu", LU(n + 1));
        if (g_readback) {
            pass_readback(n);
        }
    }
}

/* --- when the frame capture runs ---------------------------------------------------- */

/* Starts one of this kind, of the frame that ends with present `frame`, in
   place of any that runs. */
static void cap_start(uint64_t frame, uint32_t kind, uint32_t max_lines)
{
    g_cap_on = true;
    g_cap_kind = kind;
    g_cap_skip = false;
    g_cap_max = max_lines;
    g_cap_lines = g_cap_records = 0;
    g_cap_frame = frame;
}

/* Ends any capture before its time. */
static void cap_stop(const char *why)
{
    g_cap_image_left = 0;
    g_cap_on = false;
    O2N_INFO("NVN cap: frame %lu ends: %u records, %u logged (%s)", LU(g_cap_frame), g_cap_records,
             g_cap_lines, why);
}

/* The replay has seen that the game registered its first image: from here
   the compute work is logged, and the passes. */
static void cap_image_start(void)
{
    const uint64_t n = g_presents_seen;
    g_cap_image_done = true;
    g_pass_first = n;
    if (!g_o2n_gfx.diagnostics) {
        O2N_INFO("NVN: first image of the game registered at present %lu (no capture or pass "
                 "summary: diagnostics are off)",
                 LU(n));
        return;
    }
    g_cap_image_left = CAP_IMAGE_FRAMES - 1;
    cap_start(0, CAP_COMPUTE, CAP_IMAGE_LINES); /* the lines are for all of its frames */
    O2N_INFO("NVN cap: first image of the game registered: here is the compute work of this frame "
             "and the next %u",
             g_cap_image_left);
    pass_start();
    O2N_INFO("NVN pass: now that a first image is registered, here are the passes of frame %lu",
             LU(n + 1));
}

static void hls_present(void);

/* The capture of the frame after present n, if there is one. */
static void cap_next(uint64_t n)
{
    const uint32_t periodic = diag_index(n);
    if (periodic) {
        cap_start(n + 1, CAP_SCENE, CAP_3D_LINES);
        O2N_INFO("NVN cap: here are the commands of frame %lu (periodic diagnostic %u), but only "
                 "of passes that draw into 1 to 3 colour targets",
                 LU(n + 1), periodic);
        return;
    }
    if (g_pass_first && n == g_pass_first + 300) {
        cap_start(n + 1, CAP_ALL, CAP_IMAGE_LINES);
        O2N_INFO("NVN cap: here are all commands of frame %lu, as 300 presents went by since a "
                 "first image was registered",
                 LU(n + 1));
        return;
    }
    for (uint32_t i = 0; i < sizeof(k_cap_at) / sizeof(k_cap_at[0]); i++) {
        if (n == k_cap_at[i]) {
            cap_start(n + 1, CAP_ALL, CAP_MAX_LINES);
            O2N_INFO("NVN cap: here are all commands of frame %lu, up to its present", LU(n + 1));
        }
    }
}

/* At each present of the game, its n-th: the capture of a frame ends, and one
   of the next may start. */
static void cap_present(uint64_t n)
{
    hls_present(); /* the destination-alpha pictures come first */
    if (g_cap_on) {
        g_cap_on = false;
        O2N_INFO("NVN cap: frame %lu ends: %u records, %u logged", LU(g_cap_frame), g_cap_records,
                 g_cap_lines);
    }
    if (g_hl == 2) {
        g_hl = 3; /* that was its frame */
    }
    if (g_cap_image_left) {
        const uint32_t so_far = g_cap_lines;
        g_cap_image_left--;
        cap_start(n + 1, CAP_COMPUTE, CAP_IMAGE_LINES);
        g_cap_lines = so_far;
        O2N_INFO("NVN cap: from here on, the compute work of frame %lu", LU(n + 1));
    } else if (g_o2n_gfx.diagnostics) {
        cap_next(n);
    }
}

/* Logs the records lo to hi of q as a capture does, from the flight recorder.
   Vertex buffer 0 is followed on the way, for the draws among them. */
static void hl_dump(const NvnQueueHost *q, uint64_t lo, uint64_t hi)
{
    const uint32_t qi = queue_index(q);
    const uint64_t oldest = q->records >= FR_N ? q->records - FR_N + 1 : 1;
    if (qi >= FR_QUEUES) {
        return;
    }
    for (uint64_t i = lo > oldest ? lo : oldest; i <= hi && cap_room(); i++) {
        uint8_t pl[512] = {0};
        uint32_t op, size, kept;
        if (fr_get(qi, i, &op, &size, pl, sizeof(pl), &kept) != 1) {
            continue;
        }
        const RecBuffer *b = (const RecBuffer *)pl;
        const RecWords *w = (const RecWords *)pl;
        if (op == OP_VBUF && !b->slot) {
            g_cap_vb = b->addr;
            g_cap_vb_size = b->size;
        } else if (op == OP_VSTREAM && w->n) {
            g_cap_vb_stride = w->words[0];
        }
        cap_log(q, i, op, pl, kept);
    }
}

/* Whether slot is a texture of one of the game's windows. */
static bool window_tex(uint32_t slot)
{
    for (const NvnWinHost *w = g_nvn.wins; slot && w < g_nvn.wins + NVN_MAX_WINDOWS; w++) {
        const int32_t n = !w->used                       ? 0
                          : w->ntex < NVN_WINDOW_TEXTURES ? w->ntex
                                                          : NVN_WINDOW_TEXTURES;
        for (int32_t i = 0; i < n; i++) {
            if (w->tex[i] == slot) {
                return true;
            }
        }
    }
    return false;
}

/* --- destination-alpha snapshots (diagnostic, once a run) ---------------------------
 *
 * Which draw leaves the alpha that a later blend reads? With the
 * destination-alpha capture, and only with the diagnostics setting: pictures
 * of the texture that is presented, at the first blend state into it that
 * reads its alpha or writes alpha alone, and after each draw into it from
 * there on, HLS_MAX in all; and of those draws uniform buffer 0 of the
 * vertex and fragment stages and some vertices. Once the GPU has made the
 * copies they go to hl-snap.bin: {"O2HL", 1, pictures, draws, sizeof(HlsSnap),
 * sizeof(HlsDraw), HLS_UBO, HLS_VSTRIDE}, the HlsSnaps, the HlsDraws, the
 * pictures. */
#define HLS_MAX 5u
#define HLS_LIMIT (12u << 20) /* bytes of the pictures, on the runtime's heap */
#define HLS_UBO 256u    /* bytes kept of a uniform buffer, */
#define HLS_VERTS 16u   /* vertices of a draw, */
#define HLS_VSTRIDE 64u /* and bytes of each */
/* Both go to the file as they are. */
typedef struct {
    uint64_t record;
    uint32_t off, size; /* its texels in the pictures */
    uint32_t w, h, fmt, bpp;
    uint32_t tex, layer;
} HlsSnap;
typedef struct {
    uint64_t record;
    uint32_t op;
    uint32_t stride, nverts; /* of the vertices kept */
    uint32_t count;
    uint32_t ubo_size[2];    /* vertex stage, fragment stage */
    uint8_t ubo[2][HLS_UBO];
    int64_t vertex[HLS_VERTS]; /* their numbers, below 0: none */
    uint8_t vert[HLS_VERTS][HLS_VSTRIDE];
} HlsDraw;

enum {
    HLS_WATCHING, /* for the blend state */
    HLS_TAKING,   /* the pictures */
    HLS_COPYING,  /* the GPU has not made all of them yet */
    HLS_WRITING,  /* the file (o2n/diagfile.h) */
    HLS_OVER,
};

static struct {
    uint32_t state;
    uint32_t qi;             /* the queue, */
    RecTarget rt;            /* and its target that is followed */
    DkMemBlock block;        /* the pictures, */
    void *heap;              /* and the block's memory */
    uint32_t bpp, each, cap; /* bytes of a texel, of a picture; so many fit */
    uint32_t nsnap, ndraw;
    HlsSnap snap[HLS_MAX];
    HlsDraw draw[HLS_MAX];
    DkFence copied;
    uint64_t sent;           /* the present at which that fence was sent */
    bool signalled;          /* it was seen in time */
    O2nDiagFile file;
    uint32_t hdr[8];
    O2nDiagSeg seg[3 + HLS_MAX];
} g_hls;

static void hls_free(void)
{
    if (g_hls.block) {
        dkMemBlockDestroy(g_hls.block);
    }
    free(g_hls.heap);
    g_hls.block = NULL;
    g_hls.heap = NULL;
}

/* A picture of the target as it is at this place in q's commands. */
static void hls_take(NvnQueueHost *q)
{
    const NvnTexHost *t = nvn_tex_host(g_hls.rt.tex);
    DkImageView v;
    if (g_hls.nsnap >= g_hls.cap || !t || !t->ok || !target_view(&g_hls.rt, &v)) {
        return;
    }
    const uint32_t w = level_side(t->width, v.mipLevelOffset);
    const uint32_t h = level_side(t->height, v.mipLevelOffset);
    HlsSnap *s = &g_hls.snap[g_hls.nsnap];
    *s = (HlsSnap){.record = q->records, .off = g_hls.nsnap * g_hls.each,
                   .size = w * h * g_hls.bpp, .w = w, .h = h, .fmt = t->format, .bpp = g_hls.bpp,
                   .tex = g_hls.rt.tex, .layer = v.layerOffset};
    g_hls.nsnap++;
    /* Behind the draws before it, and before those behind it. */
    dkCmdBufBarrier(q->cb, DkBarrier_Full, 0);
    rb_copy(q, &v, 0, 0, w, h, dkMemBlockGetGpuAddr(g_hls.block) + s->off);
    dkCmdBufBarrier(q->cb, DkBarrier_Full, 0);
}

/* Starts with the target queue qi has bound. One try. */
static void hls_arm(NvnQueueHost *q, uint32_t qi)
{
    g_hls.state = HLS_OVER;
    const RecTarget *rt = &g_hl_cur_target[qi];
    const NvnTexHost *t = nvn_tex_host(rt->tex);
    g_hls.bpp = t ? texel_bytes(t->format) : 0;
    if (!g_hls.bpp || !t->ok || !t->width || !t->height) {
        O2N_INFO("NVN hl: no snapshots, as texture %u, the target, is not one to copy from",
                 rt->tex);
        return;
    }
    g_hls.each = (t->width * t->height * g_hls.bpp + 255) & ~255u;
    g_hls.cap = HLS_LIMIT / g_hls.each;
    g_hls.cap = g_hls.cap < HLS_MAX ? g_hls.cap : HLS_MAX;
    if (!g_hls.cap) {
        O2N_INFO("NVN hl: no snapshots, as texture %u with its %ux%u takes more memory than they "
                 "may", rt->tex,
                 t->width, t->height);
        return;
    }
    const uint32_t size =
        (g_hls.cap * g_hls.each + DK_MEMBLOCK_ALIGNMENT - 1) & ~(DK_MEMBLOCK_ALIGNMENT - 1);
    DkMemBlockMaker mk;
    dkMemBlockMakerDefaults(&mk, g_nvn.dev, size);
    mk.storage = g_hls.heap = memalign(DK_MEMBLOCK_ALIGNMENT, size);
    if (mk.storage) {
        memset(mk.storage, RB_NONE, size);
        g_hls.block = memblock_create(&mk);
    }
    if (!g_hls.block) {
        hls_free();
        O2N_INFO("NVN hl: no snapshots, as they did not get their %u KiB", size >> 10);
        return;
    }
    g_hls.rt = *rt;
    g_hls.qi = qi;
    g_hls.nsnap = g_hls.ndraw = 0;
    g_hls.state = HLS_TAKING;
    hls_take(q);
    O2N_INFO("NVN hl: texture %u (%ux%u fmt 0x%x) is copied at record %lu of queue %u, and then "
             "again whenever something was drawn into it, %u times",
             rt->tex, t->width, t->height, t->format, LU(q->records), qi + 1, g_hls.cap - 1);
}

/* No more pictures: a fence behind them, in q's commands or on its own. */
static void hls_end(NvnQueueHost *q, bool in_stream)
{
    g_hls.state = HLS_COPYING;
    g_hls.sent = g_presents_seen;
    if (in_stream) {
        dkCmdBufSignalFence(q->cb, &g_hls.copied, true);
        return;
    }
    dkQueueSignalFence(q->q, &g_hls.copied, true);
    dkQueueFlush(q->q);
    queue_sent(q->q);
}

/* The numbers of a draw's first vertices; of an indexed one different ones,
   from its first 256 indices. */
static void hls_vertices(HlsDraw *d, uint32_t op, const void *pl)
{
    if (op != OP_DRAW_IDX) {
        const RecDraw *r = pl;
        d->count = r->count;
        d->nverts = r->count < HLS_VERTS ? r->count : HLS_VERTS;
        for (uint32_t i = 0; i < d->nverts; i++) {
            d->vertex[i] = (int64_t)r->first + i;
        }
        return;
    }
    const RecDrawIdx *r = pl;
    const uint32_t size = index_size(r->type), n = r->count < 256 ? r->count : 256;
    const uint8_t *ib = n ? cap_cpu(r->ib, (uint64_t)n * size) : NULL;
    d->count = r->count;
    for (uint32_t i = 0; ib && i < n && d->nverts < HLS_VERTS; i++) {
        const int64_t v = (int64_t)index_at(ib, size, i) + r->base_vertex;
        uint32_t k = 0;
        while (k < d->nverts && d->vertex[k] != v) {
            k++;
        }
        if (k == d->nverts) {
            d->vertex[d->nverts++] = v;
        }
    }
}

/* Up to max bytes of the uniform buffer bound at slot 0 of a stage. */
static uint32_t hls_constants(const uint64_t bound[2], uint8_t *to, uint32_t max)
{
    const uint32_t n = bound[1] < max ? (uint32_t)bound[1] : max;
    const uint8_t *from = bound[0] && n ? cap_cpu(bound[0], n) : NULL;
    if (!from) {
        return 0;
    }
    memcpy(to, from, n);
    return n;
}

/* The bytes of d's vertices in the vertex buffer the capture knows; zeros
   for one that is not all inside it. */
static void hls_vertex_bytes(HlsDraw *d)
{
    const uint32_t n = d->stride < HLS_VSTRIDE ? d->stride : HLS_VSTRIDE;
    if (!n) {
        return;
    }
    for (uint32_t i = 0; i < d->nverts; i++) {
        const uint64_t at = (uint64_t)d->vertex[i] * d->stride;
        if (d->vertex[i] < 0 || at + n > g_cap_vb_size) {
            continue;
        }
        const uint8_t *from = cap_cpu(g_cap_vb + at, n);
        if (from) {
            memcpy(d->vert[i], from, n);
        }
    }
}

/* After a draw while pictures are taken: if it was into the target, what it
   read and a picture. */
static void hls_after_draw(NvnQueueHost *q, uint32_t op, const void *pl)
{
    const uint32_t qi = queue_index(q);
    const bool ours = qi == g_hls.qi && g_hl_cur_rt[qi] == g_hls.rt.tex;
    if (!ours || g_hls.ndraw == HLS_MAX) {
        return;
    }
    HlsDraw *const d = &g_hls.draw[g_hls.ndraw++];
    *d = (HlsDraw){.record = q->records, .op = op, .stride = g_cap_vb_stride};
    for (uint32_t stage = 0; stage < 2; stage++) {
        d->ubo_size[stage] = hls_constants(q->rs.bound.ubo[stage][0], d->ubo[stage], HLS_UBO);
    }
    hls_vertices(d, op, pl);
    hls_vertex_bytes(d);
    hls_take(q);
    if (g_hls.nsnap >= g_hls.cap || g_hls.ndraw == HLS_MAX) {
        hls_end(q, true); /* no room for more */
    }
}

/* The launcher's thread is through with hl-snap.bin. */
static void hls_done(O2nDiagFile *file, bool ok)
{
    const char *const late = g_hls.signalled ? "" : " (the GPU had not signalled)";
    O2N_INFO("NVN hl: %s: %u snapshot(s) and %u draw(s) %s%s", file->path, g_hls.nsnap,
             g_hls.ndraw, ok ? "written" : "could not be written", late);
}

/* Hands the file to the launcher's main thread. False: it takes no more. */
static bool hls_write(void)
{
    const uint32_t hdr[8] = {0x4c48324fu /* "O2HL" */, 1, g_hls.nsnap, g_hls.ndraw,
                             sizeof(HlsSnap), sizeof(HlsDraw), HLS_UBO, HLS_VSTRIDE};
    memcpy(g_hls.hdr, hdr, sizeof(hdr));
    g_hls.seg[0] = (O2nDiagSeg){g_hls.hdr, sizeof(g_hls.hdr)};
    g_hls.seg[1] = (O2nDiagSeg){g_hls.snap, g_hls.nsnap * sizeof(HlsSnap)};
    g_hls.seg[2] = (O2nDiagSeg){g_hls.draw, g_hls.ndraw * sizeof(HlsDraw)};
    O2nDiagFile *d = &g_hls.file;
    d->size = g_hls.seg[0].size + g_hls.seg[1].size + g_hls.seg[2].size;
    const uint8_t *pictures = dkMemBlockGetCpuAddr(g_hls.block);
    for (uint32_t i = 0; i < g_hls.nsnap; i++) {
        g_hls.seg[3 + i] = (O2nDiagSeg){pictures + g_hls.snap[i].off, g_hls.snap[i].size};
        d->size += g_hls.snap[i].size;
    }
    o2n_snprintf(d->path, sizeof(d->path), "%s/hl-snap.bin", o2n_log_dir());
    d->segs = g_hls.seg;
    d->nsegs = 3 + g_hls.nsnap;
    d->fill = NULL;
    d->done = hls_done;
    d->ctx = NULL;
    if (o2n_diagfile_post(d)) {
        return true;
    }
    O2N_ERR("NVN hl: no room left in the queue of diagnostic files; %s is not written", d->path);
    return false;
}

/* At each present: goes on to the next state when it can. */
static void hls_present(void)
{
    bool over = false;
    switch (g_hls.state) {
    case HLS_TAKING: {
        /* The frame had fewer draws. */
        NvnQueueHost *q = &g_nvn.queues[g_hls.qi];
        over = !q->q;
        if (!over) {
            hls_end(q, false);
        }
        break;
    }
    case HLS_COPYING:
        g_hls.signalled = dkFenceWait(&g_hls.copied, 0) == DkResult_Success;
        if (g_hls.signalled || g_presents_seen >= g_hls.sent + 120) {
            g_hls.state = HLS_WRITING;
            over = !hls_write();
        }
        break;
    case HLS_WRITING:
        over = !o2n_diagfile_busy(&g_hls.file);
        break;
    default:
        break;
    }
    if (over) {
        hls_free();
        g_hls.state = HLS_OVER;
    }
}
