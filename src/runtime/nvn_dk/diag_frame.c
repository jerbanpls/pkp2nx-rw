/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* The passes of a diagnostic frame. */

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
             p->clears, p->copies, p->tex, p->w, p->h, p->fmt, p->ncolor, p->depth, p->view[0],
             p->view[1], past);
}

/* Ends queue qi's pass, if it has one. It counts, and may be read back,
   without a line too. */
static void pass_end(uint32_t qi)
{
    PassSum *const p = &g_sum.of[qi];
    if (p->open) {
        const uint32_t number = g_sum.passes++;
        p->open = false;
        rb_pass(qi, p, number);
        if (number < PASS_MAX_LINES) {
            pass_log(qi, p);
        }
    }
}

/* A pass with the targets r, or none: work before the frame's first bind. */
static void pass_begin(PassSum *p, const NvnQueueHost *q, const RecRenderTargets *r)
{
    memset(p, 0, sizeof(*p));
    p->open = true;
    p->view[0] = p->view[1] = -1;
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

/* The first viewport a pass gets, in whole numbers. */
static void pass_viewport(PassSum *p, const RecFloats *r)
{
    if (r->n && r->first == 0 && p->view[0] < 0) {
        for (uint32_t i = 0; i < 2; i++) {
            p->view[i] = (int32_t)r->v[2 + i];
        }
    }
}

/* A record of a frame with summaries. */
static void pass_record(const NvnQueueHost *q, const CapRec *rec)
{
    const uint32_t qi = queue_index(q);
    if (qi >= PASS_QUEUES) {
        return;
    }
    PassSum *const p = &g_sum.of[qi];
    if (rec->op == OP_RENDER_TARGETS) {
        pass_end(qi);
        pass_begin(p, q, rec->pl);
        return;
    }
    if (!p->open) {
        pass_begin(p, q, NULL);
    }
    switch (rec->op) {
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
    case OP_VIEWPORTS:
        pass_viewport(p, rec->pl);
        break;
    default:
        break;
    }
}

/* The summaries start with what is replayed now. */
static void pass_start(void)
{
    memset(&g_sum, 0, sizeof(g_sum));
    g_sum.on = true;
}

/* The frame with summaries that present n ends. The queues' last passes are
   submitted by now, so a readback finds no place left to copy from them, and
   waits for the GPU from here. (The present probe reads the picture they
   made.) */
static void pass_frame_end(uint64_t n)
{
    if (g_rb.state == RB_RECORDS) {
        g_rb.state = RB_ON_GPU;
        g_rb.due = n + 2;
    }
    for (uint32_t qi = 0; qi < PASS_QUEUES; qi++) {
        pass_end(qi);
    }
    g_sum.on = false;
    O2N_INFO("NVN pass: frame %lu ends: %u passes (%u not logged)", LU(n), g_sum.passes,
             g_sum.passes > PASS_MAX_LINES ? g_sum.passes - PASS_MAX_LINES : 0);
}

/* The base of the diagnostic frames, for a game without an image so far. */
static void diag_base_late(uint64_t n)
{
    if (g_diag.base || n < DIAG_BASE_LATEST) {
        return;
    }
    g_diag.base = n;
    if (g_o2n_gfx.diagnostics) {
        O2N_INFO("NVN pass: at present %lu no image is registered yet: the diagnostic frames "
                 "are counted from here (readbacks %d presents on%s)",
                 LU(n), DIAG_FIRST, g_diag.readback ? "" : "; off without gpu_readback");
    }
}

/* At each present of the game, its n-th. */
static void pass_present(uint64_t n)
{
    g_presents_seen = n;
    diag_base_late(n);
    if (g_sum.on) {
        pass_frame_end(n);
    }
    rb_poll(n);
    const DiagPlan next = diag_plan(n);
    if (!next.summary) {
        return;
    }
    pass_start();
    O2N_INFO("NVN pass: from here on, the passes of frame %lu", LU(n + 1));
    if (next.readback) {
        uint32_t crops = next.periodic;
        if (crops && o2n_diagfile_busy(&g_rb_out.file)) {
            ONCE("NVN rb: a readback has no crops: the rb file before it is not written yet");
            crops = 0;
        }
        rb_begin(n + 1, crops);
    }
}

/* The destination-alpha pictures: which draw leaves the alpha that a later
   blend reads? With that capture, and only with the diagnostics setting:
   pictures of the texture that is presented, at the first blend state into it
   that reads its alpha or writes alpha alone, and after each draw into it
   from there on, HLS_MAX in all; and of those draws uniform buffer 0 of the
   vertex and fragment stages and some vertices. Once the GPU has made the
   copies they go to hl-snap.bin: an HlsHead, the HlsSnaps, the HlsDraws, the
   pictures. The first three are the file's own layout. */
#define HLS_MAX 5u
#define HLS_LIMIT (12u << 20) /* bytes of the pictures, on the runtime's heap */
#define HLS_UBO 256u    /* bytes kept of a uniform buffer, */
#define HLS_VERTS 16u   /* vertices of a draw, */
#define HLS_VSTRIDE 64u /* and bytes of each */
typedef struct {
    uint32_t magic, version, snaps, draws, snap_size, draw_size, ubo, vstride;
} HlsHead;
typedef struct {
    uint64_t record;    /* the picture is of behind it */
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
_Static_assert(sizeof(HlsSnap) == 40 && sizeof(HlsDraw) == 1696, "hl-snap.bin");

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
    DkMemBlock block;        /* the pictures */
    uint32_t bpp, each, cap; /* bytes of a texel, of a picture; so many fit */
    HlsHead head;            /* counts the snaps and draws */
    HlsSnap snap[HLS_MAX];
    HlsDraw draw[HLS_MAX];
    DkFence copied;
    uint64_t sent;           /* the present at which that fence was sent */
    bool signalled;          /* it was seen in time */
    O2nDiagFile file;
    O2nDiagSeg seg[3 + HLS_MAX];
} g_hls;

/* It is over, however far it came. */
static void hls_close(void)
{
    heap_block_drop(&g_hls.block, &g_hls.file);
    g_hls.state = HLS_OVER;
}

/* The device goes. */
static void hls_drop(void)
{
    if (g_hls.state != HLS_WATCHING) {
        hls_close();
    }
}

static bool hls_full(void)
{
    return g_hls.head.snaps >= g_hls.cap || g_hls.head.draws == HLS_MAX;
}

/* A picture of the target as it is at this place in q's commands. */
static void hls_picture(NvnQueueHost *q)
{
    const NvnTexHost *const t = nvn_tex_host(g_hls.rt.tex);
    DkImageView v;
    if (g_hls.head.snaps >= g_hls.cap || !t || !t->ok || !target_view(&g_hls.rt, &v)) {
        return;
    }
    HlsSnap s = {.record = q->records, .off = g_hls.head.snaps * g_hls.each,
                 .w = level_side(t->width, v.mipLevelOffset),
                 .h = level_side(t->height, v.mipLevelOffset),
                 .fmt = t->format, .bpp = g_hls.bpp, .tex = g_hls.rt.tex, .layer = v.layerOffset};
    s.size = s.w * s.h * s.bpp;
    g_hls.snap[g_hls.head.snaps++] = s;
    /* Behind the draws before it, and before those behind it. */
    dkCmdBufBarrier(q->cb, DkBarrier_Full, 0);
    rb_copy(q, &v, 0, 0, s.w, s.h, dkMemBlockGetGpuAddr(g_hls.block) + s.off);
    dkCmdBufBarrier(q->cb, DkBarrier_Full, 0);
}

/* How many pictures of t there can be, and their size. 0 (logged): none. */
static uint32_t hls_layout(uint32_t tex, const NvnTexHost *t)
{
    g_hls.bpp = t ? texel_bytes(t->format) : 0;
    if (!g_hls.bpp || !t->ok || !t->width || !t->height) {
        O2N_INFO("NVN hl: no snapshots, as texture %u, the target, is not one to copy from", tex);
        return 0;
    }
    g_hls.each = (t->width * t->height * g_hls.bpp + 255) & ~255u;
    const uint32_t fit = HLS_LIMIT / g_hls.each;
    if (!fit) {
        O2N_INFO("NVN hl: no snapshots, as texture %u with its %ux%u takes more memory than they "
                 "may",
                 tex, t->width, t->height);
    }
    return fit < HLS_MAX ? fit : HLS_MAX;
}

/* Starts with the target queue qi has bound. One try. */
static void hls_begin(NvnQueueHost *q, uint32_t qi)
{
    g_hls.state = HLS_OVER;
    g_hls.rt = g_hl.bound[qi];
    const uint32_t tex = g_hls.rt.tex;
    const NvnTexHost *const t = nvn_tex_host(tex);
    g_hls.cap = hls_layout(tex, t);
    if (!g_hls.cap) {
        return;
    }
    const uint32_t size =
        (g_hls.cap * g_hls.each + DK_MEMBLOCK_ALIGNMENT - 1) & ~(DK_MEMBLOCK_ALIGNMENT - 1);
    g_hls.block = heap_block(size);
    if (!g_hls.block) {
        O2N_INFO("NVN hl: no snapshots, as they did not get their %u KiB", size >> 10);
        return;
    }
    memset(dkMemBlockGetCpuAddr(g_hls.block), RB_NONE, size);
    g_hls.qi = qi;
    g_hls.head = (HlsHead){.magic = 0x4c48324fu /* "O2HL" */, .version = 1,
                           .snap_size = sizeof(HlsSnap), .draw_size = sizeof(HlsDraw),
                           .ubo = HLS_UBO, .vstride = HLS_VSTRIDE};
    g_hls.state = HLS_TAKING;
    hls_picture(q);
    O2N_INFO("NVN hl: texture %u (%ux%u fmt 0x%x) is copied at record %lu of queue %u, and then "
             "again whenever something was drawn into it, %u times",
             tex, t->width, t->height, t->format, LU(q->records), qi + 1, g_hls.cap - 1);
}

/* The fence behind the last picture is on its way to the GPU. */
static void hls_sent(void)
{
    g_hls.sent = g_presents_seen;
    g_hls.state = HLS_COPYING;
}

/* The numbers of a draw's first vertices; of an indexed one different ones,
   from its first 256 indices. */
static void hls_vertices(HlsDraw *d, uint32_t op, const void *pl)
{
    if (op == OP_DRAW_IDX) {
        const RecDrawIdx *const x = pl;
        d->count = x->count;
        d->nverts = draw_vertices(x, 256, d->vertex, HLS_VERTS);
        return;
    }
    const RecDraw *const r = pl;
    d->count = r->count;
    d->nverts = r->count < HLS_VERTS ? r->count : HLS_VERTS;
    for (uint32_t i = 0; i < d->nverts; i++) {
        d->vertex[i] = (int64_t)r->first + i;
    }
}

/* A draw while pictures are taken: if it was into the target, what it read
   and a picture. */
static void hls_after_draw(NvnQueueHost *q, uint32_t op, const void *pl)
{
    const uint32_t qi = queue_index(q);
    if (qi != g_hls.qi || g_hl.bound[qi].tex != g_hls.rt.tex) {
        return;
    }
    HlsDraw *const d = &g_hls.draw[g_hls.head.draws++];
    *d = (HlsDraw){.record = q->records, .op = op, .stride = g_hl.vb.stride};
    for (uint32_t stage = 0; stage < 2; stage++) {
        const uint64_t *const ubo = q->rs.bound.ubo[stage][0];
        const uint32_t n = ubo[1] < HLS_UBO ? (uint32_t)ubo[1] : HLS_UBO;
        const void *const from = cpu_view(ubo[0], n);
        if (from) {
            memcpy(d->ubo[stage], from, n);
            d->ubo_size[stage] = n;
        }
    }
    hls_vertices(d, op, pl);
    const uint32_t bytes = d->stride < HLS_VSTRIDE ? d->stride : HLS_VSTRIDE;
    for (uint32_t i = 0; i < d->nverts; i++) {
        const void *const from = vertex_bytes(d->vertex[i], bytes);
        if (from) { /* else zeros */
            memcpy(d->vert[i], from, bytes);
        }
    }
    hls_picture(q);
    if (hls_full()) {
        dkCmdBufSignalFence(q->cb, &g_hls.copied, true);
        hls_sent();
    }
}

/* The launcher's thread is through with hl-snap.bin. */
static void hls_done(O2nDiagFile *file, bool ok)
{
    const char *const late = g_hls.signalled ? "" : " (the GPU had not signalled)";
    O2N_INFO("NVN hl: %s: %u snapshot(s) and %u draw(s) %s%s", file->path, g_hls.head.snaps,
             g_hls.head.draws, ok ? "written" : "could not be written", late);
}

/* Hands the file to the launcher's main thread. False (logged): it takes no
   more. */
static bool hls_send_file(void)
{
    O2nDiagFile *const d = &g_hls.file;
    const uint8_t *const pictures = dkMemBlockGetCpuAddr(g_hls.block);
    uint32_t n = 0;
    g_hls.seg[n++] = (O2nDiagSeg){&g_hls.head, sizeof(g_hls.head)};
    g_hls.seg[n++] = (O2nDiagSeg){g_hls.snap, g_hls.head.snaps * sizeof(HlsSnap)};
    g_hls.seg[n++] = (O2nDiagSeg){g_hls.draw, g_hls.head.draws * sizeof(HlsDraw)};
    for (uint32_t i = 0; i < g_hls.head.snaps; i++) {
        g_hls.seg[n++] = (O2nDiagSeg){pictures + g_hls.snap[i].off, g_hls.snap[i].size};
    }
    *d = (O2nDiagFile){.segs = g_hls.seg, .nsegs = n, .done = hls_done};
    for (uint32_t i = 0; i < n; i++) {
        d->size += g_hls.seg[i].size;
    }
    o2n_snprintf(d->path, sizeof(d->path), "%s/hl-snap.bin", o2n_log_dir());
    if (!o2n_diagfile_post(d)) {
        O2N_ERR("NVN hl: no room left in the queue of diagnostic files; %s is not written",
                d->path);
        return false;
    }
    return true;
}

/* At each present: goes on to the next state when it can. */
static void hls_present(void)
{
    switch (g_hls.state) {
    case HLS_TAKING: { /* the frame had fewer draws */
        NvnQueueHost *const q = &g_nvn.queues[g_hls.qi];
        if (!q->q) {
            hls_close();
            break;
        }
        /* Not by queue_flush, which leaves out a queue that failed. */
        dkQueueSignalFence(q->q, &g_hls.copied, true);
        dkQueueFlush(q->q);
        queue_sent(q->q);
        hls_sent();
        break;
    }
    case HLS_COPYING:
        g_hls.signalled = dkFenceWait(&g_hls.copied, 0) == DkResult_Success;
        if (g_hls.signalled || g_presents_seen >= g_hls.sent + 120) {
            g_hls.state = HLS_WRITING;
            if (!hls_send_file()) {
                hls_close();
            }
        }
        break;
    case HLS_WRITING:
        if (!o2n_diagfile_busy(&g_hls.file)) {
            hls_close();
        }
        break;
    default:
        break;
    }
}

/* When the frame capture runs. */

/* Starts one of `frames` frames in place of any that runs; the first ends
   with present `frame`. */
static void cap_start(uint32_t kind, uint32_t frames, uint64_t frame)
{
    g_cap = (__typeof__(g_cap)){.kind = kind, .frames = frames, .frame = frame};
}

/* The line at the end of a frame that was captured. */
static void cap_end_log(const char *why)
{
    O2N_INFO("NVN cap: frame %lu ends: %u records, %u logged%s", LU(g_cap.frame), g_cap.records,
             g_cap.lines, why);
}

/* For the fault reports: a capture that runs ends here, whatever was to come
   of it. */
static void cap_stop(const char *why)
{
    if (g_cap.kind != CAP_NONE) {
        char text[80];
        o2n_snprintf(text, sizeof(text), " (%s)", why);
        g_cap.kind = CAP_NONE;
        cap_end_log(text);
    }
}

/* The replay has seen that the game registered an image. The first time in a
   run the compute work is logged from here on, and the passes. */
static void first_image_seen(void)
{
    static bool seen;
    if (seen) {
        return;
    }
    seen = true;
    const uint64_t n = g_presents_seen;
    g_diag.base = n;
    if (!g_o2n_gfx.diagnostics) {
        O2N_INFO("NVN: first image of the game registered at present %lu (no capture or pass "
                 "summary: diagnostics are off)",
                 LU(n));
        return;
    }
    cap_start(CAP_COMPUTE, CAP_COMPUTE_FRAMES, 0);
    O2N_INFO("NVN cap: first image of the game registered: here is the compute work of this frame "
             "and the next %u",
             CAP_COMPUTE_FRAMES - 1);
    pass_start();
    O2N_INFO("NVN pass: now that a first image is registered, here are the passes of frame %lu",
             LU(n + 1));
}

/* The capture of the frame after present n, if there is one. */
static void cap_next(uint64_t n)
{
    const uint32_t periodic = diag_plan(n).periodic;
    if (periodic) {
        cap_start(CAP_SCENE, 1, n + 1);
        O2N_INFO("NVN cap: here are the commands of frame %lu (periodic diagnostic %u), but only "
                 "of passes that draw into 1 to 3 colour targets",
                 LU(n + 1), periodic);
        return;
    }
    if (diag_since(n) == 300) {
        cap_start(CAP_LATER, 1, n + 1);
        O2N_INFO("NVN cap: here are all commands of frame %lu, as 300 presents went by since a "
                 "first image was registered",
                 LU(n + 1));
        return;
    }
    for (uint32_t i = 0; i < sizeof(k_cap_at) / sizeof(k_cap_at[0]); i++) {
        if (n == k_cap_at[i]) {
            cap_start(CAP_FRAME, 1, n + 1);
            O2N_INFO("NVN cap: here are all commands of frame %lu, up to its present", LU(n + 1));
        }
    }
}

/* At each present of the game, its n-th: a captured frame ends, and its
   capture goes on with the next one or another may start. */
static void cap_present(uint64_t n)
{
    hls_present(); /* the destination-alpha pictures come first */
    if (g_hl.state == HL_RUNS) {
        g_hl.state = HL_OVER; /* that was its frame */
    }
    if (g_cap.kind != CAP_NONE) {
        cap_end_log("");
        if (--g_cap.frames) { /* of compute work; the lines go on counting */
            g_cap.frame = n + 1;
            g_cap.records = 0;
            O2N_INFO("NVN cap: from here on, the compute work of frame %lu", LU(n + 1));
            return;
        }
        g_cap.kind = CAP_NONE;
    }
    if (g_o2n_gfx.diagnostics) {
        cap_next(n);
    }
}

/* Logs the records first to last of q as a capture does, from the flight
   recorder. Vertex buffer 0 is followed on the way, for the draws among
   them. */
static void hl_dump(const NvnQueueHost *q, uint64_t first, uint64_t last)
{
    for (uint64_t i = first; i <= last && cap_room(); i++) {
        FrEntry e;
        FrPayload pl;
        CapRec rec;
        if (!fr_find(queue_index(q), i, &e) || !fr_fetch(&e, &pl, &rec)) {
            continue;
        }
        const RecBuffer *const b = rec.pl;
        const RecWords *const w = rec.pl;
        if (rec.op == OP_VBUF && !b->slot) {
            g_hl.vb.addr = b->addr;
            g_hl.vb.size = b->size;
        } else if (rec.op == OP_VSTREAM && w->n) {
            g_hl.vb.stride = w->words[0];
        }
        cap_log(q, i, &rec);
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
