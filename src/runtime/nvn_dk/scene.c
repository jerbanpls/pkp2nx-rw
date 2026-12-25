/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* Has the GPU done every list the queue sent? The newest list's fence says so
   in one uncached read (no driver call without a timeout), its report maybe
   later. */
static bool ring_dry(QueueRing *r)
{
    const bool fenced = !g_dry_fence_off && r->last_fence_seq == r->seq;
    return (fenced && dkFenceWait(&r->last_fence, 0) == DkResult_Success) ||
           list_passed(r, r->seq - 1) == 1;
}

/* The submit each queue replays: when its last list ended, how many it ended
   early, whether it may, and whether frame pacing times it (its start is
   written, its end is not). */
typedef struct {
    uint64_t t0;
    uint32_t n;
    bool on, timed;
} SubmitSplit;
static SubmitSplit g_split[NVN_MAX_QUEUES];
/* Lists ended early on all queues: all of them, those for a GPU with nothing
   to do, and those of frames not shown. */
static uint64_t g_split_lists, g_split_dry, g_split_lists_un;
/* The game's submits replayed for frames shown [0] and not shown [1]: their
   number, ticks and records, all queues. */
typedef struct {
    uint64_t n, ticks, recs;
} ReplaySum;
static ReplaySum g_rp[2];

static void fp_mark_from(uint8_t from);
static bool fp_mark(NvnQueueHost *q, uint32_t kind);
static bool fp_split_end(NvnQueueHost *q);

/* The timing of q's submit around a gap between two of its lists. If there is
   no room for both marks the open start stays, and the gap counts as busy. */
static bool split_time_stop(NvnQueueHost *q)
{
    return g_split[q - g_nvn.queues].timed && fp_split_end(q);
}

static void split_time_go(NvnQueueHost *q, bool stopped, uint8_t from)
{
    if (stopped) {
        const bool timed = fp_mark(q, O2N_PT_SUBMIT_START);
        g_split[q - g_nvn.queues].timed = timed;
        if (timed) {
            fp_mark_from(from);
        }
    }
}

/* Sends the queue's list and starts the next. */
static void list_split(NvnQueueHost *q)
{
    const bool stopped = split_time_stop(q);
    ring_submit(q);
    ring_begin(q);
    split_time_go(q, stopped, O2N_PT_FROM_SPLIT);
    /* A sync the GPU has passed by now may be all a game thread waits for: it
       need not wait for the rest of this replay as well. */
    (void)o2n_nvn_serve_early();
}

/* The runtime's upscaler inside a submit: the list so far is sent with a
   fence at its end, the upscaler works on its own queue between the two
   fences, and the next list waits for the second. */
static bool up_list_end(NvnQueueHost *q, NvnUpFences *f)
{
    const bool stopped = split_time_stop(q);
    dkCmdBufSignalFence(q->cb, &f->before, true);
    ring_submit(q);
    return stopped;
}

static void up_list_begin(NvnQueueHost *q, NvnUpFences *f, bool ran, bool stopped)
{
    ring_begin(q);
    if (ran) {
        dkCmdBufWaitFence(q->cb, &f->done);
        /* The queue's texture cache may have the picture from before. */
        dkCmdBufBarrier(q->cb, DkBarrier_None, DkInvalidateFlags_Image);
    }
    split_time_go(q, stopped, O2N_PT_FROM_RESUME);
}

static void up_settings_off(void)
{
    g_o2n_gfx.scene_upscale = 0;
    g_o2n_gfx.scene_fxaa = false;
}

/* scene_upscale (o2n_scene_upscale). The game stretches its scene to the
   picture with one small draw. That draw is made at the scene's size, in the
   corner of the target where viewport 0 starts, and the runtime's upscaler
   fills the target from there on its own queue. scene_fxaa puts the runtime's
   FXAA in front (with its bilinear pass for the game's stretch when there is
   no upscaler).
     The draw is known by what it reads and writes: a full-screen triangle or
   quad, viewport 0 over the whole of one colour target, and a fragment
   shader that reads a texture which was made smaller in its place (NvnTexHost
   full_w: lowered by the render size or dynamic resolution) and was first of
   the target's size. The game knows nothing of the smaller size, so the
   shader can only read it by texture coordinates, and a smaller viewport
   gives the same picture smaller. A scene that is not lowered is no stretch,
   and gets no FXAA. */
typedef struct {
    const NvnTexHost *t; /* the target */
    uint32_t w, h;       /* the scene's size, */
    uint32_t src;        /* and its texture slot */
    uint32_t mode;       /* scene_upscale: the upscaler */
    bool fxaa;           /* scene_fxaa: FXAA before it */
} SceneStretch;
static uint32_t g_ss_done; /* stretches the upscaler did */

/* The scene upscaler failed: the game's own stretch from now on, and no
   anti-aliasing where the runtime's FXAA stood in for the game's. */
static void scene_stretch_off(void)
{
    const bool fxaa = g_o2n_gfx.scene_fxaa;
    o2n_up_failed();
    O2N_ERR("NVN: upscale: that error ends it: from now on the game stretches its scene itself%s",
            fxaa ? ", and there is no anti-aliasing, as FXAA goes too" : "");
    up_settings_off();
}

/* A lowered scene has its target's shape but for rounding. A lowered texture
   of another shape is something else, such as a preview panel in a menu. */
static bool scene_shape_ok(uint32_t w, uint32_t h, uint32_t tw, uint32_t th)
{
    const uint64_t fits = ((uint64_t)w * th + tw / 2u) / tw;
    const uint64_t slack = 2u + h / 64u;
    return fits <= h + slack && h <= fits + slack;
}

/* The slot of the lowered scene that s reads for target t, its size in ss;
   0: none. UINT32_MAX: two of different sizes. */
static uint32_t stretch_source(const NvnReplayState *rs, const NvnShader *s, const NvnTexHost *t,
                               SceneStretch *ss)
{
    uint32_t found = 0;
    for (uint32_t k = 0; k < s->ntex; k++) {
        const uint32_t slot = s->tex[k].slot;
        const uint64_t handle = rs->bound.tex[NVN_STAGE_FRAGMENT][slot & 31];
        if ((slot & O2N_PACK_TEX_FROM_IMAGE) || !handle) {
            continue;
        }
        const NvnRegEntry *e = nvn_reg_find(false, (uint32_t)(handle & 0xFFFFFu));
        const NvnTexHost *x = e ? nvn_tex_host(e->slot) : NULL;
        if (!x || !x->ok || x->full_w != t->width || x->full_h != t->height) {
            continue;
        }
        if (found && (x->width != ss->w || x->height != ss->h)) {
            return UINT32_MAX;
        }
        found = e->slot;
        ss->w = x->width;
        ss->h = x->height;
    }
    return found;
}

/* Why a draw that reads the lowered scene is not taken for its stretch. The
   first that holds is the one told. */
enum {
    STRETCH_OK,
    STRETCH_SIZES,
    STRETCH_COLOURS,
    STRETCH_DEPTH,
    STRETCH_LEVEL,
    STRETCH_VIEWPORT,
    STRETCH_LARGER,
    STRETCH_SHAPE,
    STRETCH_WHYS,
};
static const char *const k_stretch_why[STRETCH_WHYS] = {
    [STRETCH_SIZES] = "reads two lowered textures of different sizes",
    [STRETCH_COLOURS] = "has more than one colour target",
    [STRETCH_DEPTH] = "tests or writes depth",
    [STRETCH_LEVEL] = "has a smaller level as its target",
    [STRETCH_VIEWPORT] = "leaves part of the target outside viewport 0",
    [STRETCH_LARGER] = "reads a scene larger than the target",
    [STRETCH_SHAPE] = "reads a picture whose shape differs from the target's",
};

/* A depth target may be bound as long as the draw leaves it alone: then the
   viewport changes nothing about it, and the upscaler writes the colour
   target only. With no depth/stencil state seen it might not. */
static bool depth_in_use(const NvnReplayState *rs)
{
    const DkDepthStencilState *const ds = &rs->depth.state;
    return rs->rt.last.depth.tex && (!rs->depth.set || ds->depthTestEnable ||
                                     ds->depthWriteEnable || ds->stencilTestEnable ||
                                     rs->depth.bounds);
}

/* Is all of texture t under viewport 0? */
static bool viewport_covers(const DkViewport *v, const NvnTexHost *t)
{
    return v->x == 0.0f && v->y == 0.0f && v->width == (float)t->width &&
           v->height == (float)t->height;
}

/* A STRETCH_ value for a draw whose lowered scene ss names. */
static uint32_t stretch_check(const NvnReplayState *rs, const SceneStretch *ss)
{
    const NvnTexHost *const t = ss->t;
    const NvnView *const view = &rs->rt.last.color[0].view;
    if (ss->src == UINT32_MAX) {
        return STRETCH_SIZES;
    }
    if (rs->rt.last.ncolor != 1) {
        return STRETCH_COLOURS;
    }
    if (depth_in_use(rs)) {
        return STRETCH_DEPTH;
    }
    if ((view->set & NVN_VIEW_LEVELS) && view->base_level) {
        return STRETCH_LEVEL;
    }
    if (!viewport_covers(&rs->view.port[0], t)) {
        return STRETCH_VIEWPORT;
    }
    if (!ss->w || !ss->h || ss->w > t->width || ss->h > t->height) {
        return STRETCH_LARGER;
    }
    return scene_shape_ok(ss->w, ss->h, t->width, t->height) ? STRETCH_OK : STRETCH_SHAPE;
}

/* A refused draw says why, twice for each reason. */
static SELDOM void stretch_refused_log(const NvnReplayState *rs, uint32_t count,
                                       const SceneStretch *ss, uint32_t why)
{
    static uint8_t told[STRETCH_WHYS];
    if (told[why] >= 2) {
        return;
    }
    told[why]++;
    const uint32_t depth = rs->rt.last.depth.tex;
    const TexFacts z = tex_facts(depth);
    const DkViewport *const v = &rs->view.port[0];
    O2N_INFO_LONG("NVN: upscale: the game's own stretch stays for a draw of %u vertices that "
                  "reads a lowered scene (%ux%u) into texture %u (%ux%u), because %s "
                  "(viewport 0 %d,%d %dx%d; depth target %u %ux%u, depth/stencil state %s: "
                  "test %u write %u stencil %u, bounds %u)",
                  count, ss->w, ss->h, rs->rt.last.color[0].tex, ss->t->width, ss->t->height,
                  k_stretch_why[why], (int)v->x, (int)v->y, (int)v->width, (int)v->height, depth,
                  z.w, z.h, rs->depth.set ? "seen" : "not seen",
                  (unsigned)rs->depth.state.depthTestEnable,
                  (unsigned)rs->depth.state.depthWriteEnable,
                  (unsigned)rs->depth.state.stencilTestEnable, (unsigned)rs->depth.bounds);
}

/* The full-size texture a stretch could go into, NULL for a draw that cannot
   be one. Asked at every draw while the scene upscaler is on. */
static inline const NvnTexHost *stretch_target(const NvnReplayState *rs, uint32_t count,
                                               uint32_t instances)
{
    if (count > 6 || instances != 1 || !rs->rt.set || !rs->rt.last.ncolor) {
        return NULL;
    }
    const NvnTexHost *const t = nvn_tex_host(rs->rt.last.color[0].tex);
    return t && t->ok && !t->full_w ? t : NULL;
}

/* Is this draw the scene's stretch? */
static bool scene_stretch_find(const NvnReplayState *rs, uint32_t count, uint32_t instances,
                               SceneStretch *ss)
{
    const NvnTexHost *const t = stretch_target(rs, count, instances);
    const NvnShader *const s =
        t ? prog_stage_shader(rs->prog.gfx[DkStage_Fragment], DkStage_Fragment) : NULL;
    if (!s) {
        return false;
    }
    ss->t = t;
    ss->w = ss->h = 0;
    ss->src = stretch_source(rs, s, t, ss);
    if (!ss->src) {
        return false;
    }
    const uint32_t why = stretch_check(rs, ss);
    if (why != STRETCH_OK) {
        stretch_refused_log(rs, count, ss, why);
    }
    return why == STRETCH_OK;
}

static O2nUpRect whole_rect(uint32_t w, uint32_t h)
{
    return (O2nUpRect){0, 0, w, h};
}

/* Texture t, and the part of it a job reads or draws. */
static NvnUpPicture up_picture(const NvnTexHost *t, O2nUpRect part)
{
    return (NvnUpPicture){
        .img = &t->img, .format = t->format, .w = t->width, .h = t->height, .part = part};
}

/* From the scene's corner of the target to all of it. */
static NvnUpWork scene_work(const SceneStretch *ss)
{
    return (NvnUpWork){.mode = ss->mode,
                       .fxaa = ss->fxaa,
                       .from = up_picture(ss->t, whole_rect(ss->w, ss->h)),
                       .to = up_picture(ss->t, whole_rect(ss->t->width, ss->t->height))};
}

/* The guarded calls into the upscaler are functions of their own: after a
   jump back no local of theirs is read. */
static __attribute__((noinline)) bool scene_ready(const SceneStretch *ss)
{
    const NvnUpWork work = scene_work(ss);
    NvnGuard guard;
    if (GUARD_TRY(&guard)) {
        guard_log("the scene upscaler's set-up");
        scene_stretch_off();
        return false;
    }
    const bool ok = o2n_up_scene_ready(&work);
    GUARD_END(&guard);
    if (!ok) {
        /* The upscaler has said why. */
        if (ss->fxaa) {
            ONCE("NVN: upscale: no FXAA (the game's scene has no anti-aliasing); it is stretched "
                 "as the game does it");
        }
        up_settings_off();
    }
    return ok;
}

static __attribute__((noinline)) bool scene_run(const SceneStretch *ss, NvnUpFences *f)
{
    const NvnUpWork work = scene_work(ss);
    NvnGuard g;
    if (GUARD_TRY(&g)) {
        guard_log("the scene upscaler");
        scene_stretch_off();
        return false;
    }
    const bool ok = o2n_up_scene(&work, f);
    GUARD_END(&g);
    return ok;
}

/* The part of a run of n from at on that lies below end. */
static uint32_t run_below(uint32_t at, uint32_t n, uint32_t end)
{
    const uint32_t room = at < end ? end - at : 0;
    return n < room ? n : room;
}

/* Viewport 0, and scissor 0 if the game set one, end at the scene's size. */
static void scene_area_set(DkCmdBuf cb, const NvnReplayState *rs, const SceneStretch *ss)
{
    DkViewport area = rs->view.port[0];
    area.width = (float)ss->w;
    area.height = (float)ss->h;
    dkCmdBufSetViewports(cb, 0, &area, 1);
    if (!rs->view.scissor0_set) {
        return;
    }
    const DkScissor *const now = &rs->view.scissor0;
    const DkScissor cut = {.x = now->x,
                           .y = now->y,
                           .width = run_below(now->x, now->width, ss->w),
                           .height = run_below(now->y, now->height, ss->h)};
    dkCmdBufSetScissors(cb, 0, &cut, 1);
}

/* The first stretch the upscaler took. */
static void scene_stretch_note(const RecRenderTargets *rt, const SceneStretch *ss)
{
    const NvnTexHost *from = nvn_tex_host(ss->src);
    char depth[64] = "";
    if (rt->depth.tex) {
        o2n_snprintf(depth, sizeof(depth),
                     "; depth target %u is bound, but no depth is read or written", rt->depth.tex);
    }
    O2N_INFO("NVN: upscale: found where the game stretches its scene, texture %u (%ux%u, made as "
             "%ux%u), into texture %u (%ux%u, format 0x%x%s). In its place runs %s",
             ss->src, ss->w, ss->h, from ? from->full_w : 0u, from ? from->full_h : 0u,
             rt->color[0].tex, ss->t->width, ss->t->height, ss->t->format, depth,
             o2n_up_passes(ss->mode, ss->fxaa));
}

/* Before a draw: true if it is the stretch and the upscaler takes it. The
   draw then covers the scene's size only. */
static bool scene_stretch_begin(NvnQueueHost *q, uint32_t count, uint32_t instances,
                                SceneStretch *ss)
{
    if (!scene_stretch_find(&q->rs, count, instances, ss)) {
        return false;
    }
    ss->mode = g_o2n_gfx.scene_upscale;
    ss->fxaa = g_o2n_gfx.scene_fxaa;
    switch (ss->t->format) {
    case NVN_FORMAT_RGBA8:
    case NVN_FORMAT_RGBA8_SRGB: /* the targets nvn_upscale.c has */
        break;
    default:
        ONCE("NVN: upscale: the scene upscaler cannot write the format 0x%x of the target the game "
             "stretches its scene into: the game's own stretch stays%s",
             ss->t->format, ss->fxaa ? ", without FXAA" : "");
        return false;
    }
    if (!scene_ready(ss)) {
        return false;
    }
    scene_area_set(q->cb, &q->rs, ss);
    if (!g_ss_done) {
        scene_stretch_note(&q->rs.rt.last, ss);
    }
    return true;
}

/* After it: viewport and scissor as they were, then the upscaler. */
static void scene_stretch_end(NvnQueueHost *q, const SceneStretch *ss)
{
    dkCmdBufSetViewports(q->cb, 0, &q->rs.view.port[0], 1);
    if (q->rs.view.scissor0_set) {
        dkCmdBufSetScissors(q->cb, 0, &q->rs.view.scissor0, 1);
    }
    static NvnUpFences f;
    const bool stopped = up_list_end(q, &f);
    const bool ran = scene_run(ss, &f);
    up_list_begin(q, &f, ran, stopped);
    if (ran) {
        g_ss_done++;
    } else {
        ONCE("NVN: upscale: a draw was made small for the scene upscaler, which then failed: in "
             "this frame the scene fills only a corner");
    }
}

/* The DLSS stand-in's copy (nvnCommandBufferEvaluateDlss in nvn.c, marked
   REC_T2T_DLSS) through the upscaler: from the network's input to its output,
   FXAA first with scene_fxaa. An evaluation that does not enlarge gets the
   FXAA alone, or stays the copy. */
static void dlss_off(const char *what)
{
    guard_log(what);
    O2N_ERR("NVN: upscale: that error turned it off; what stands in for DLSS copies with a filter "
            "as before");
    o2n_up_failed();
    up_settings_off();
}

static __attribute__((noinline)) bool dlss_ready(const NvnUpWork *w)
{
    NvnGuard g;
    if (GUARD_TRY(&g)) {
        dlss_off("the DLSS stand-in's upscaler set-up");
        return false;
    }
    const bool ok = o2n_up_dlss_ready(w);
    GUARD_END(&g);
    return ok;
}

static __attribute__((noinline)) bool dlss_run(const NvnUpWork *w, NvnUpFences *f)
{
    NvnGuard g;
    if (GUARD_TRY(&g)) {
        dlss_off("the DLSS stand-in's upscaler");
        return false;
    }
    const bool ok = o2n_up_dlss(w, f);
    GUARD_END(&g);
    return ok;
}

/* What of an evaluation the upscaler cannot take, NULL if nothing. */
static const char *dlss_refused(const RecCopyT2T *r, const NvnTexHost *in, const NvnTexHost *out)
{
    if (!in || !out || !in->ok || !out->ok) {
        return "a texture without an image";
    }
    if (in->cut || out->cut) {
        return "a texture with levels left out (texture_size)";
    }
    if (in->buffer || out->buffer || in->target != NVN_TARGET_2D ||
        out->target != NVN_TARGET_2D) {
        return "a texture that is not 2D";
    }
    if (in->samples > 1 || out->samples > 1) {
        return "a multisampled texture";
    }
    if (r->src.view.set || r->dst.view.set) {
        return "a texture view";
    }
    const NvnCopyRegion *s = &r->sr, *d = &r->dr;
    if (s->x < 0 || s->y < 0 || s->width <= 0 || s->height <= 0 || d->x < 0 || d->y < 0 ||
        d->width <= 0 || d->height <= 0) {
        return "an empty or negative rectangle";
    }
    if (s->width > d->width || s->height > d->height) {
        return "an output smaller than its input";
    }
    return NULL;
}

static O2nUpRect region_rect(const NvnCopyRegion *r)
{
    return (O2nUpRect){(uint32_t)r->x, (uint32_t)r->y, (uint32_t)r->width, (uint32_t)r->height};
}

/* False: the caller makes the filtered copy. */
static bool dlss_upscale(NvnQueueHost *q, const RecCopyT2T *r)
{
    const NvnTexHost *const in = nvn_tex_host(r->src.tex), *const out = nvn_tex_host(r->dst.tex);
    const char *why = dlss_refused(r, in, out);
    static uint32_t told;
    if (why && told++ < 4) {
        O2N_INFO("NVN: upscale: the filtered copy stays for a DLSS evaluation (texture %u, %dx%d, "
                 "to texture %u, %dx%d): it has %s",
                 r->src.tex, r->sr.width, r->sr.height, r->dst.tex, r->dr.width, r->dr.height,
                 why);
    }
    if (why) {
        return false;
    }
    const O2nUpRect from = region_rect(&r->sr), to = region_rect(&r->dr);
    const NvnUpWork work = {.mode = g_o2n_gfx.scene_upscale,
                            .fxaa = g_o2n_gfx.scene_fxaa,
                            .from = up_picture(in, from),
                            .to = up_picture(out, to)};
    const bool same_size = from.w == to.w && from.h == to.h;
    if ((same_size && !work.fxaa) || !dlss_ready(&work)) {
        return false;
    }
    static NvnUpFences f;
    const bool stopped = up_list_end(q, &f);
    const bool ran = dlss_run(&work, &f);
    up_list_begin(q, &f, ran, stopped);
    if (!ran) {
        ONCE("NVN: upscale: no upscaler for the DLSS stand-in from %ux%u to %ux%u (formats 0x%x "
             "and 0x%x); the filtered copy does it",
             from.w, from.h, to.w, to.h, in->format, out->format);
    }
    return ran;
}
