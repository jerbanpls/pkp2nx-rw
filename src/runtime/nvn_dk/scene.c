/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* Has the GPU done all the queue sent? The newest list's fence says so in one
   uncached read (no driver call without a timeout), its report maybe later. */
static bool queue_dry(QueueRing *ring)
{
    const uint32_t newest = ring->seq - 1;
    if (!g_replay_off.dry_fence && ring->last_fence_seq == ring->seq &&
        dkFenceWait(&ring->last_fence, 0) == DkResult_Success) {
        return true;
    }
    return list_passed(ring, newest) == 1;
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

/* Sends the open list of a submit, with *end signalled as its last command if
   that is asked for. The next one begins with list_open. The timing of the
   submit stops in between, and true says that it did; without room for both
   marks its start stays open, and the gap counts as busy. */
static bool list_close(NvnQueueHost *q, DkFence *end)
{
    const bool stopped = g_split[queue_index(q)].timed && fp_split_end(q);
    if (end) {
        dkCmdBufSignalFence(q->cb, end, true);
    }
    ring_submit(q);
    return stopped;
}

/* The next list. after: the fence of another queue's work for this one, NULL
   without. from: what the timing calls the gap (O2N_PT_FROM_*). */
static void list_open(NvnQueueHost *q, DkFence *after, bool stopped, uint8_t from)
{
    ring_begin(q);
    if (after) {
        dkCmdBufWaitFence(q->cb, after);
        /* The queue's texture cache may have the picture from before. */
        dkCmdBufBarrier(q->cb, DkBarrier_None, DkInvalidateFlags_Image);
    }
    if (stopped) {
        const bool timed = fp_mark(q, O2N_PT_SUBMIT_START);
        g_split[queue_index(q)].timed = timed;
        if (timed) {
            fp_mark_from(from);
        }
    }
}

/* An early list: what there is goes to the GPU, and the replay goes on. */
static void list_early(NvnQueueHost *q)
{
    const bool stopped = list_close(q, NULL);
    list_open(q, NULL, stopped, O2N_PT_FROM_SPLIT);
    /* A sync the GPU has passed by now may be all a game thread waits for: it
       need not wait for the rest of this replay as well. */
    (void)o2n_nvn_serve_early();
}

static void up_settings_off(void)
{
    g_o2n_gfx.scene_upscale = 0;
    g_o2n_gfx.scene_fxaa = false;
}

/* The scene upscaler failed: the game's own stretch from now on, and no
   anti-aliasing where the runtime's FXAA stood in for the game's. */
static void scene_error(void)
{
    const char *const also =
        g_o2n_gfx.scene_fxaa ? ", and there is no anti-aliasing, as FXAA goes too" : "";
    o2n_up_failed();
    O2N_ERR("NVN: upscale: that error ends it: from now on the game stretches its scene itself%s",
            also);
    up_settings_off();
}

static void dlss_error(void)
{
    O2N_ERR("NVN: upscale: that error turned it off; what stands in for DLSS copies with a filter "
            "as before");
    o2n_up_failed();
    up_settings_off();
}

/* Runs job(ctx) in a guard. False: an error jumped out of it; the log names it
   as `what`. The one that jumps is a function of its own, so a caller's
   locals are what they were. */
static __attribute__((noinline)) bool guarded(const char *what, void (*job)(void *), void *ctx)
{
    NvnGuard guard;
    if (GUARD_TRY(&guard)) {
        guard_log(what);
        return false;
    }
    job(ctx);
    GUARD_END(&guard);
    return true;
}

/* A call into the upscaler. */
typedef struct {
    enum { UP_SCENE_READY, UP_SCENE, UP_DLSS_READY, UP_DLSS } call;
    const NvnUpWork *work;
    NvnUpFences *f;
    bool yes; /* its answer */
} UpJob;

static void up_job(void *ctx)
{
    UpJob *const j = ctx;
    switch (j->call) {
    case UP_SCENE_READY: j->yes = o2n_up_scene_ready(j->work); break;
    case UP_SCENE:       j->yes = o2n_up_scene(j->work, j->f); break;
    case UP_DLSS_READY:  j->yes = o2n_up_dlss_ready(j->work); break;
    case UP_DLSS:        j->yes = o2n_up_dlss(j->work, j->f); break;
    }
}

/* Its answer. After an error, no: the settings are off then (*failed). */
static bool up_call(UpJob job, bool *failed)
{
    static const struct {
        const char *name;
        void (*error)(void);
    } k_call[] = {
        [UP_SCENE_READY] = {"the scene upscaler's set-up", scene_error},
        [UP_SCENE] = {"the scene upscaler", scene_error},
        [UP_DLSS_READY] = {"the DLSS stand-in's upscaler set-up", dlss_error},
        [UP_DLSS] = {"the DLSS stand-in's upscaler", dlss_error},
    };
    *failed = !guarded(k_call[job.call].name, up_job, &job);
    if (*failed) {
        k_call[job.call].error();
        return false;
    }
    return job.yes;
}

/* The runtime's upscaler inside a submit: the list so far is sent with a
   fence at its end, the upscaler works on its own queue between the two
   fences, and the next list waits for the second. */
static bool up_between_lists(NvnQueueHost *q, UpJob job)
{
    static NvnUpFences f;
    bool failed;
    job.f = &f;
    const bool stopped = list_close(q, &f.before);
    const bool did = up_call(job, &failed);
    list_open(q, did ? &f.done : NULL, stopped, O2N_PT_FROM_RESUME);
    return did;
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

/* The stretch in work, from the check before its draw to the end after it.
   There is one at a time, and here it is not on the stack of each draw.
   Both pictures are the target: the scene is in its corner. The settings are
   taken with it, as an error can turn them off. */
static struct {
    NvnUpWork work;
    uint32_t done; /* those the upscaler did */
} g_stretch;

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

/* A lowered scene has its target's shape but for rounding. A lowered texture
   of another shape is something else, such as a preview panel in a menu. */
static bool same_shape(Size2 scene, const NvnTexHost *t)
{
    /* The height that belongs to the scene's width. */
    const uint64_t due = ((uint64_t)scene.w * t->height + t->width / 2u) / t->width;
    const uint64_t off = due > scene.h ? due - scene.h : scene.h - due;
    return off <= 2u + scene.h / 64u;
}

/* The lowered scene a draw reads. */
typedef struct {
    Size2 size;
    uint32_t slot; /* of its texture; 0: it reads none, UINT32_MAX: two of different sizes */
} LoweredScene;

/* The one that s reads for target t. */
static LoweredScene stretch_source(const NvnReplayState *rs, const NvnShader *s,
                                   const NvnTexHost *t)
{
    LoweredScene found = {{0, 0}, 0};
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
        if (found.slot && (x->width != found.size.w || x->height != found.size.h)) {
            found.slot = UINT32_MAX;
            break;
        }
        found = (LoweredScene){{x->width, x->height}, e->slot};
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

/* A STRETCH_ value for a draw of that scene over texture t. */
static uint32_t stretch_check(const NvnReplayState *rs, const NvnTexHost *t,
                              const LoweredScene *scene)
{
    const Size2 size = scene->size;
    const NvnView *const view = &rs->rt.last.color[0].view;
    if (scene->slot == UINT32_MAX) {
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
    if (!size.w || !size.h || size.w > t->width || size.h > t->height) {
        return STRETCH_LARGER;
    }
    return same_shape(size, t) ? STRETCH_OK : STRETCH_SHAPE;
}

/* A refused draw says why, twice for each reason. */
static SELDOM void stretch_refused_log(const NvnReplayState *rs, uint32_t count,
                                       const NvnTexHost *t, Size2 scene, uint32_t why)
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
                  count, scene.w, scene.h, rs->rt.last.color[0].tex, t->width, t->height,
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

/* From the scene's corner of the target to all of it. */
static NvnUpWork scene_work(const NvnTexHost *t, Size2 scene)
{
    return (NvnUpWork){.mode = g_o2n_gfx.scene_upscale,
                       .fxaa = g_o2n_gfx.scene_fxaa,
                       .from = up_picture(t, whole_rect(scene.w, scene.h)),
                       .to = up_picture(t, whole_rect(t->width, t->height))};
}

/* Is the upscaler ready for the work? If not, the settings go off. */
static bool scene_ready(const NvnUpWork *work)
{
    bool failed;
    const bool ready = up_call((UpJob){.call = UP_SCENE_READY, .work = work}, &failed);
    if (ready || failed) {
        return ready;
    }
    /* The upscaler has said why. */
    if (work->fxaa) {
        ONCE("NVN: upscale: no FXAA (the game's scene has no anti-aliasing); it is stretched "
             "as the game does it");
    }
    up_settings_off();
    return false;
}

/* The part of a run of n from at on that lies below end. */
static uint32_t run_below(uint32_t at, uint32_t n, uint32_t end)
{
    const uint32_t room = at < end ? end - at : 0;
    return n < room ? n : room;
}

/* Viewport 0, and scissor 0 if the game set one, end at the scene's size. */
static void scene_area_set(DkCmdBuf cb, const NvnReplayState *rs, Size2 scene)
{
    DkViewport area = rs->view.port[0];
    area.width = (float)scene.w;
    area.height = (float)scene.h;
    dkCmdBufSetViewports(cb, 0, &area, 1);
    if (!rs->view.scissor0_set) {
        return;
    }
    const DkScissor *const now = &rs->view.scissor0;
    const DkScissor cut = {.x = now->x,
                           .y = now->y,
                           .width = run_below(now->x, now->width, scene.w),
                           .height = run_below(now->y, now->height, scene.h)};
    dkCmdBufSetScissors(cb, 0, &cut, 1);
}

/* The first stretch the upscaler took. */
static void scene_stretch_note(const RecRenderTargets *rt, const LoweredScene *scene,
                               const NvnUpWork *work)
{
    const NvnTexHost *from = nvn_tex_host(scene->slot);
    const NvnUpPicture *const to = &work->to;
    char depth[64] = "";
    if (rt->depth.tex) {
        o2n_snprintf(depth, sizeof(depth),
                     "; depth target %u is bound, but no depth is read or written", rt->depth.tex);
    }
    O2N_INFO("NVN: upscale: found where the game stretches its scene, texture %u (%ux%u, made as "
             "%ux%u), into texture %u (%ux%u, format 0x%x%s). In its place runs %s",
             scene->slot, scene->size.w, scene->size.h, from ? from->full_w : 0u,
             from ? from->full_h : 0u, rt->color[0].tex, to->w, to->h, to->format, depth,
             o2n_up_passes(work->mode, work->fxaa));
}

/* Before a draw: true if it is the stretch and the upscaler takes it. The
   draw then covers the scene's size only. */
static bool scene_stretch_begin(NvnQueueHost *q, uint32_t count, uint32_t instances)
{
    const NvnReplayState *const rs = &q->rs;
    const NvnTexHost *const t = stretch_target(rs, count, instances);
    const NvnShader *const s =
        t ? prog_stage_shader(rs->prog.gfx[DkStage_Fragment], DkStage_Fragment) : NULL;
    if (!s) {
        return false;
    }
    const LoweredScene scene = stretch_source(rs, s, t);
    if (!scene.slot) {
        return false;
    }
    const uint32_t why = stretch_check(rs, t, &scene);
    if (why != STRETCH_OK) {
        stretch_refused_log(rs, count, t, scene.size, why);
        return false;
    }
    g_stretch.work = scene_work(t, scene.size);
    switch (t->format) {
    case NVN_FORMAT_RGBA8:
    case NVN_FORMAT_RGBA8_SRGB: /* the targets nvn_upscale.c has */
        break;
    default:
        ONCE("NVN: upscale: the scene upscaler cannot write the format 0x%x of the target the game "
             "stretches its scene into: the game's own stretch stays%s",
             t->format, g_stretch.work.fxaa ? ", without FXAA" : "");
        return false;
    }
    if (!scene_ready(&g_stretch.work)) {
        return false;
    }
    scene_area_set(q->cb, rs, scene.size);
    if (!g_stretch.done) {
        scene_stretch_note(&rs->rt.last, &scene, &g_stretch.work);
    }
    return true;
}

/* After it: viewport and scissor as they were, then the upscaler. */
static void scene_stretch_end(NvnQueueHost *q)
{
    dkCmdBufSetViewports(q->cb, 0, &q->rs.view.port[0], 1);
    if (q->rs.view.scissor0_set) {
        dkCmdBufSetScissors(q->cb, 0, &q->rs.view.scissor0, 1);
    }
    if (up_between_lists(q, (UpJob){.call = UP_SCENE, .work = &g_stretch.work})) {
        g_stretch.done++;
    } else {
        ONCE("NVN: upscale: a draw was made small for the scene upscaler, which then failed: in "
             "this frame the scene fills only a corner");
    }
}

/* Why the upscaler cannot take one side of an evaluation: it samples plain 2D
   pictures by texture coordinates. A bit for each reason, the first is told. */
enum { DLSS_NO_IMAGE, DLSS_CUT, DLSS_NOT_2D, DLSS_SAMPLES, DLSS_VIEW, DLSS_WHYS };
static uint32_t dlss_side_refused(const RecTarget *side)
{
    const NvnTexHost *const t = nvn_tex_host(side->tex);
    if (!t || !t->ok) {
        return 1u << DLSS_NO_IMAGE;
    }
    const bool flat = !t->buffer && t->target == NVN_TARGET_2D;
    return (t->cut ? 1u << DLSS_CUT : 0) | (flat ? 0 : 1u << DLSS_NOT_2D) |
           (t->samples > 1 ? 1u << DLSS_SAMPLES : 0) | (side->view.set ? 1u << DLSS_VIEW : 0);
}

/* What of an evaluation the upscaler cannot take, NULL if nothing. */
static const char *dlss_refused(const RecCopyT2T *r)
{
    static const char *const k_why[DLSS_WHYS] = {
        [DLSS_NO_IMAGE] = "a texture without an image",
        [DLSS_CUT] = "a texture with levels left out (texture_size)",
        [DLSS_NOT_2D] = "a texture that is not 2D",
        [DLSS_SAMPLES] = "a multisampled texture",
        [DLSS_VIEW] = "a texture view",
    };
    const uint32_t whys = dlss_side_refused(&r->src) | dlss_side_refused(&r->dst);
    if (whys) {
        return k_why[__builtin_ctz(whys)];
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

/* The DLSS stand-in's copy (nvnCommandBufferEvaluateDlss in nvn.c, marked
   REC_T2T_DLSS) through the upscaler: from the network's input to its output,
   FXAA first with scene_fxaa. An evaluation that does not enlarge gets the
   FXAA alone, or stays the copy. False: the caller makes the filtered copy. */
static bool dlss_upscale(NvnQueueHost *q, const RecCopyT2T *r)
{
    const NvnTexHost *const in = nvn_tex_host(r->src.tex), *const out = nvn_tex_host(r->dst.tex);
    const char *why = dlss_refused(r);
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
    bool failed;
    if ((same_size && !work.fxaa) ||
        !up_call((UpJob){.call = UP_DLSS_READY, .work = &work}, &failed)) {
        return false;
    }
    const bool ran = up_between_lists(q, (UpJob){.call = UP_DLSS, .work = &work});
    if (!ran) {
        ONCE("NVN: upscale: no upscaler for the DLSS stand-in from %ux%u to %ux%u (formats 0x%x "
             "and 0x%x); the filtered copy does it",
             from.w, from.h, to.w, to.h, in->format, out->format);
    }
    return ran;
}
