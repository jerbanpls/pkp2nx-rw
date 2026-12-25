/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* An indirect draw with its arguments at args. False: draw_ready left it out. */
static bool draw_indirect_at(NvnQueueHost *q, bool indexed, const RecDrawIndirect *r)
{
    if (!draw_ready(q)) {
        return false;
    }
    const DkPrimitive prim = (DkPrimitive)r->prim;
    mk_indirect(q, r->indirect);
    if (!indexed) {
        dkCmdBufDrawIndirect(q->cb, prim, r->indirect);
        return true;
    }
    dkCmdBufBindIdxBuffer(q->cb, (DkIdxFormat)r->type, r->ib);
    dkCmdBufDrawIndexedIndirect(q->cb, prim, r->indirect);
    return true;
}

/* nvnCommandBufferMultiDraw*IndirectCount. The number of draws is in GPU
   memory and deko3d wants it from the CPU, so everything recorded so far is
   sent and waited for, and the count read. */
static void multi_draw_count(NvnQueueHost *q, const RecMultiDraw *r)
{
    ONCE("NVN: MultiDraw*IndirectCount makes its queue wait for the GPU each time, as the CPU has "
         "to read the number of draws");
    ring_submit(q); /* with all that was recorded before */
    dkQueueWaitIdle(q->q);
    ring_begin(q);
    uint32_t count;
    const void *const at = cap_cpu(r->count, sizeof(count));
    if (!at) {
        ONCE("NVN: MultiDraw*IndirectCount draws nothing: the CPU cannot see the buffer with the "
             "count");
        return;
    }
    armDCacheFlush((void *)(uintptr_t)at, sizeof(count)); /* the pool may be CPU-cached */
    memcpy(&count, at, sizeof(count));
    const bool indexed = r->type != UINT32_MAX;
    const uint32_t packed = (indexed ? 5 : 4) * sizeof(uint32_t); /* a draw's arguments */
    const uint32_t step = r->stride ? r->stride : packed;
    RecDrawIndirect one = {r->prim, r->type, r->ib, r->indirect};
    for (uint32_t left = count < r->max ? count : r->max;
         left && draw_indirect_at(q, indexed, &one); left--) {
        one.indirect += step;
    }
}

/* The last event each queue waited for [0] and signalled [1]: the watchdog's
   report names the word a stuck queue may be waiting on. */
typedef struct {
    uint64_t gpu; /* the event's word */
    uint64_t rec; /* the record's number */
    uint32_t value;
    uint32_t mode;
} EvSeen;
static EvSeen g_ev_seen[NVN_MAX_QUEUES][2];

/* NVN events are GPU semaphores on the event's word. */
static void event_op(NvnQueueHost *q, const RecEvent *r)
{
    DkVariable word;
    if (!event_word(r->gpu, &word)) {
        ONCE("NVN: no GPU block holds the event at 0x%lx: nothing signals it and nothing waits for "
             "it",
             LU(r->gpu));
        return;
    }
    g_ev_seen[queue_index(q)][!r->wait] = (EvSeen){r->gpu, q->records, r->value, r->mode};
    if (r->wait) {
        /* NVNeventWaitMode: 0 equal, 1 greater or equal with wrap. */
        q->ev_wait |= 1;
        dkCmdBufWaitVariable(q->cb, &word,
                             r->mode ? DkVarCompareOp_Sequential : DkVarCompareOp_Equal, r->value);
        return;
    }
    /* By NVNeventSignalLocation: top, vertex pipe, bottom. */
    static const uint8_t k_place[] = {DkPipelinePos_Top, DkPipelinePos_Rasterizer,
                                      DkPipelinePos_Bottom};
    if (r->loc) {
        compute_wait(q); /* open compute work ends first */
    }
    /* NVNeventSignalMode: 0 write, 1 add. */
    dkCmdBufSignalVariable(q->cb, &word, r->mode ? DkVarOp_Add : DkVarOp_Set, r->value,
                           (DkPipelinePos)k_place[r->loc < 2 ? r->loc : 2]);
}

/* How many floats follow the kind of a state record (ST_*); 0: its words are
   whole numbers. */
static const uint8_t k_state_floats[] = {
    [ST_ALPHA_REF] = 1,  [ST_BLEND_COLOR] = 4, [ST_LINE_WIDTH] = 1,      [ST_POINT_SIZE] = 1,
    [ST_DILATE] = 1,     [ST_TESS_OUTER] = 4,  [ST_TESS_INNER] = 2,      [ST_COVERAGE_TABLE] = 16};

/* A state of n floats; those the record does not have are 0. */
static void state_floats(DkCmdBuf cb, const RecWords *r, uint32_t n)
{
    float f[16] = {0};
    const uint32_t have = r->n - 1;
    memcpy(f, &r->words[1], (n < have ? n : have) * sizeof(f[0]));
    switch (r->words[0]) {
    case ST_LINE_WIDTH:     dkCmdBufSetLineWidth(cb, f[0]); break;
    case ST_POINT_SIZE:     dkCmdBufSetPointSize(cb, f[0]); break;
    case ST_ALPHA_REF:      dkCmdBufSetAlphaRef(cb, f[0]); break;
    case ST_DILATE:         dkCmdBufSetConservativeRasterDilate(cb, f[0]); break;
    case ST_BLEND_COLOR:    dkCmdBufSetBlendConst(cb, f[0], f[1], f[2], f[3]); break;
    case ST_TESS_INNER:     dkCmdBufSetTessInnerLevels(cb, f[0], f[1]); break;
    case ST_TESS_OUTER:     dkCmdBufSetTessOuterLevels(cb, f[0], f[1], f[2], f[3]); break;
    case ST_COVERAGE_TABLE: dkCmdBufSetCoverageModulationTable(cb, f); break;
    }
}

/* Draws no longer depend on a render condition's memory. */
static void cond_end(NvnQueueHost *q)
{
    if (q->rs.cond.mode) {
        q->rs.cond.mode = 0;
        o2nCmdBufSetRenderCondition(q->cb, 0, 1);
    }
}

/* A render condition. With the setting off it is not used, and one from
   before the setting changed ends. */
static void state_cond(NvnQueueHost *q, const RecWords *r)
{
    NvnReplayState *const rs = &q->rs;
    g_rc_sets++;
    if (g_render_cond && r->n < 4) {
        return;
    }
    rs->render_off = 0;
    if (!g_render_cond) {
        cond_end(q);
        return;
    }
    const uint32_t mode = r->words[1], low = r->words[2], high = r->words[3];
    rs->cond.addr = (uint64_t)high << 32 | low;
    rs->cond.mode = mode & 1 ? 4 : 3; /* the hardware's: draw if not equal, if equal */
    o2nCmdBufSetRenderCondition(q->cb, rs->cond.addr, rs->cond.mode);
}

/* words: the first viewport, how many, then one word each with the source of
   x, y, z and w in its bytes. A record that does not fit does nothing. */
static void state_swizzles(NvnQueueHost *q, const RecWords *r)
{
    enum { VIEWPORTS = sizeof(q->rs.view.swizzle) / sizeof(q->rs.view.swizzle[0]) };
    if (r->n < 3) {
        return;
    }
    const uint32_t first = r->words[1], n = r->words[2];
    if (first >= VIEWPORTS || n > VIEWPORTS - first || n > r->n - 3) {
        return;
    }
    DkViewportSwizzle to[VIEWPORTS];
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t of = r->words[3 + i] & 0x07070707u;
#define AXIS(k) ((DkSwizzle)(of >> 8 * (k) & 7))
        to[i] = (DkViewportSwizzle){AXIS(0), AXIS(1), AXIS(2), AXIS(3)};
#undef AXIS
        q->rs.view.swizzle[first + i] = of;
    }
    dkCmdBufSetViewportSwizzles(q->cb, first, to, n);
}

/* Two offsets of five bits in one register. deko3d checks that in its debug
   build only: a larger x would run into y. */
static void state_subpixel(DkCmdBuf cb, uint32_t x, uint32_t y)
{
    enum { MOST = 31 };
    if (x > MOST || y > MOST) {
        ONCE("NVN: SetSubpixelPrecisionBias(%u, %u) asks for more than 31 bits and gets 31", x, y);
    }
    dkCmdBufSetSubpixelPrecisionBias(cb, x < MOST ? x : MOST, y < MOST ? y : MOST);
}

/* A state record: words[0] is its kind (ST_*), the values follow. */
static void state_op(NvnQueueHost *q, const RecWords *r)
{
    if (!r->n) {
        return;
    }
    const uint32_t kind = r->words[0];
    const uint32_t floats = kind < sizeof(k_state_floats) ? k_state_floats[kind] : 0;
    if (floats) {
        state_floats(q->cb, r, floats);
        return;
    }
    const uint32_t v = r->n > 1 ? r->words[1] : 0;
    NvnReplayState *const rs = &q->rs;
    switch (kind) {
    /* What the replay itself looks at. */
    case ST_COMPUTE_ENABLE: rs->compute_off = !v; break;
    case ST_COPY_ENABLE:    rs->copy_off = !v; break;
    case ST_RENDER_ENABLE:
        rs->render_off = !v;
        cond_end(q);
        break;
    case ST_RENDER_COND:
        state_cond(q, r);
        break;
    /* What goes out with the polygon state. */
    case ST_DEPTH_CLAMP:
    case ST_PROVOKING:
        if (kind == ST_PROVOKING) {
            rs->rast.provoking = v & 1 ? 2 : 1;
        } else {
            rs->rast.depth_clamp = v != 0;
        }
        rast_bind(q->cb, rs);
        break;
    /* What is a command of its own. */
    case ST_VIEWPORT_SWIZZLE:
        state_swizzles(q, r);
        break;
    case ST_SAMPLE_MASK:
        /* The X1 takes 16 bits. With more (a game's -1) the method
           MultisampleSampleMask is an error, and the channel is gone. */
        dkCmdBufSetSampleMask(q->cb, v & 0xFFFF);
        break;
    case ST_CONSERVATIVE:
        dkCmdBufSetConservativeRasterEnable(q->cb, v != 0);
        break;
    case ST_SUBPIXEL_BIAS:
        state_subpixel(q->cb, v, r->n > 2 ? r->words[2] : 0);
        break;
    case ST_DISCARD_COLOR:
        if (v < DK_MAX_RENDER_TARGETS) {
            dkCmdBufDiscardColor(q->cb, v);
        }
        break;
    case ST_DISCARD_DS:    dkCmdBufDiscardDepthStencil(q->cb); break;
    case ST_RESOLVE_DEPTH: dkCmdBufResolveDepthValues(q->cb); break;
    default:
        ONCE("NVN: a state record of the unknown kind %u is passed over", kind);
        break;
    }
}

/* Frames the present gate does not show (o2n/pgate.h O2nRepeat) can leave
   out work that the next shown frame does again. Without present_gate_keep
   that is whatever each of the last UNSHOWN_EVERY shown frames did: passes
   (the draws, clears and occlusion counts with the same render targets and
   origin of viewport 0), dispatches (told apart by the shader alone, as a
   grid that follows the scene's size would count from 0 at every resize),
   texture clears and resolves. Everything else runs, since no later frame
   need repeat it: a cache may be filled once, in whatever frame first wants
   a glyph, and some work is done every second frame. If a game swaps targets
   by frame parity and the gate falls in step with it, shown frames never
   repeat a pass and the others draw it; the present gate summary's counts
   tell. */
#define UNSHOWN_EVERY 30u
#define UNSHOWN_WARM 300u /* shown frames before keep mode names dropped work */
static O2nRepeat g_rep;      /* what shown frames did: passes, dispatches, clears, resolves */
static O2nRepeat g_rep_rt;   /* present_gate_keep: the targets they drew into (pass.rt_key) */
static uint32_t g_shown_gen; /* the shown frames so far */

/* The parts of the frames not shown, as the present gate summary counts
   them; a pass counts when its targets are bound. UN_DRAW is the draws of
   kept shaders, UN_KINDS a record that always runs. */
enum { UN_PASS, UN_CS, UN_CLEAR, UN_RESOLVE, UN_BUF, UN_DRAW, UN_KINDS };
static uint64_t g_un_ran[UN_KINDS], g_un_dropped[UN_KINDS], g_un_evicted;

/* Lines about what those frames do, at most UNSHOWN_NOTES of each kind and
   each thing once. */
#define UNSHOWN_NOTES 32
#define UNSHOWN_NEW 8u /* frames that new work was in none of (unshown_new) */
typedef struct {
    uint64_t key[UNSHOWN_NOTES];
    uint32_t n;
} UnNotes;
static UnNotes g_un_cs, g_un_clears, g_un_passes, g_un_news;

/* Is key's line due? Then it is taken as written. */
static bool un_note_due(UnNotes *l, uint64_t key)
{
    for (uint32_t i = 0; i < l->n; i++) {
        if (l->key[i] == key) {
            return false;
        }
    }
    if (l->n == UNSHOWN_NOTES) {
        return false;
    }
    l->key[l->n++] = key;
    return true;
}

/* The texture a pass is named by: colour target 0, else the depth target. */
static uint32_t pass_tex(const RecRenderTargets *r)
{
    return r->ncolor && r->color[0].tex ? r->color[0].tex : r->depth.tex;
}

static void unshown_note_cs(uint64_t key)
{
    const bool due = un_note_due(&g_un_cs, key);
    if (!due) {
        return;
    }
    if (g_nvn_gate.nkeep) {
        O2N_INFO("NVN: present gate: compute shader %016lx is not in present_gate_keep, so frames "
                 "not shown leave it out (line %u of at most %u)",
                 (unsigned long)key, g_un_cs.n, UNSHOWN_NOTES);
    } else {
        O2N_INFO("NVN: present gate: compute shader %016lx was not in the last frame shown, so it "
                 "runs in those that are not (line %u of at most %u)",
                 (unsigned long)key, g_un_cs.n, UNSHOWN_NOTES);
    }
}

static void unshown_note_clear(uint32_t slot, bool ran)
{
    if (!un_note_due(&g_un_clears, slot)) {
        return;
    }
    const TexFacts t = tex_facts(slot);
    O2N_INFO("NVN: present gate: frames not shown %s clears of texture %u (%ux%u, NVN format "
             "0x%x), which the last frame shown did not have (line %u of at most %u)",
             ran ? "run" : "leave out", slot, t.w, t.h, t.format, g_un_clears.n, UNSHOWN_NOTES);
}

static void unshown_note_pass(const NvnReplayState *rs, bool ran)
{
    if (!un_note_due(&g_un_passes, rs->pass.key)) {
        return;
    }
    const uint32_t slot = pass_tex(&rs->rt.last);
    const TexFacts t = tex_facts(slot);
    const DkViewport *v = &rs->view.port[0];
    O2N_INFO("NVN: present gate: frames not shown %s the draws into texture %u (%ux%u, NVN format "
             "0x%x, %u colour target(s)) with the viewport %d,%d %dx%d, which the last shown frame "
             "did not have (line %u of at most %u)",
             ran ? "run" : "leave out", slot, t.w, t.h, t.format, rs->rt.last.ncolor, (int)v->x,
             (int)v->y, (int)v->width, (int)v->height, g_un_passes.n, UNSHOWN_NOTES);
}

/* New work that ran (unshown_new). One line for a texture, not for each layer
   or level: a load can draw a great many. */
static void unshown_note_new(uint32_t slot, bool clear, const NvnReplayState *rs)
{
    if (g_shown_gen < UNSHOWN_WARM || !un_note_due(&g_un_news, (uint64_t)slot << 1 | clear)) {
        return;
    }
    const TexFacts t = tex_facts(slot);
    O2N_INFO("NVN: present gate: a frame that is not shown does work which the last %u frames did "
             "not: %s texture %u (%ux%u, NVN format 0x%x)%s, shown frame %u (line %u, %u is the "
             "limit)",
             UNSHOWN_NEW, clear ? "a clear of" : "draws into", slot, t.w, t.h, t.format,
             !clear && rs->rt.last.ncolor > 1 ? " and more colour targets" : "", g_shown_gen,
             g_un_news.n, UNSHOWN_NOTES);
}

/* A target in a key: its texture and where the view starts. */
static uint64_t target_key(const RecTarget *t, uint64_t h)
{
    const uint32_t at[3] = {t->tex, (t->view.set & NVN_VIEW_LEVELS) ? t->view.base_level : 0u,
                            (t->view.set & NVN_VIEW_LAYERS) ? t->view.min_layer : 0u};
    return o2n_repeat_hash(at, sizeof(at), h);
}

/* Viewport 0 or the targets changed: another pass, not decided yet. */
static void pass_key_update(NvnReplayState *rs)
{
    const float origin[2] = {rs->view.port[0].x, rs->view.port[0].y};
    rs->pass.gen = 0;
    rs->pass.key = o2n_repeat_hash(origin, sizeof(origin), rs->pass.rt_key);
}

static void pass_targets(NvnReplayState *rs, const RecRenderTargets *r)
{
    uint64_t key = target_key(&r->depth, r->ncolor);
    for (uint32_t i = 0; i < 8 && i < r->ncolor; i++) {
        key = target_key(&r->color[i], key);
    }
    rs->pass.rt_key = key;
    pass_key_update(rs);
}

/* The key of the compute shader a dispatch would run, 0 without one. */
static uint64_t cs_key(const NvnReplayState *rs)
{
    const NvnProgHost *p = nvn_prog_host(rs->prog.compute);
    if (!p || p->state != 1) {
        return 0;
    }
    uint32_t i = 0;
    while (i < p->n && p->sh[i]->dk_stage != DkStage_Compute) {
        i++;
    }
    return i < p->n ? p->sh[i]->key : 0;
}

/* Which part of a frame (UN_*) a record is. Of the counters only occlusion
   counts go with their pass; timestamps and the others always run. */
static uint32_t un_part(uint32_t op, const void *pl)
{
    switch (op) {
    case OP_CLEAR_COLOR: case OP_CLEAR_DS:
    case OP_DRAW: case OP_DRAW_IDX:
    case OP_DRAW_INDIRECT: case OP_DRAW_IDX_INDIRECT: case OP_MULTI_DRAW_COUNT:
        return UN_PASS;
    case OP_COUNTER: {
        const RecBuffer *c = pl;
        return c->slot == 1 || c->stage == 0 || c->stage == 16 ? UN_KINDS : UN_PASS;
    }
    case OP_DISPATCH:
    case OP_DISPATCH_INDIRECT:
        return UN_CS;
    case OP_CLEAR_TEX:
        return UN_CLEAR;
    case OP_RESOLVE:
        return UN_RESOLVE;
    case OP_CLEAR_BUF:
        return UN_BUF;
    default:
        return UN_KINDS;
    }
}

/* The key in g_rep of a dispatch, texture clear or resolve. */
static uint64_t part_key(const NvnReplayState *rs, uint32_t part, const void *pl)
{
    if (part == UN_CLEAR) {
        return target_key(&((const RecClearTex *)pl)->dst, 0x54);
    }
    if (part == UN_RESOLVE) {
        const RecResolve *r = pl;
        return target_key(&r->dst, target_key(&r->src, 0x52));
    }
    const uint64_t shader = cs_key(rs);
    return o2n_repeat_hash(&shader, sizeof(shader), 0x43);
}

/* A record of a shown frame, with the present gate on: what it does is
   remembered, a pass at its first record. */
static void unshown_mark(NvnReplayState *rs, uint32_t op, const void *pl)
{
    const uint32_t gen = g_shown_gen + 1;
    const uint32_t part = un_part(op, pl);
    bool evicted = false;
    if (part == UN_PASS) {
        if (rs->pass.gen == gen) {
            return;
        }
        rs->pass.gen = gen;
        evicted = o2n_repeat_seen(&g_rep, rs->pass.key, gen);
        if (g_nvn_gate.nkeep && o2n_repeat_seen(&g_rep_rt, rs->pass.rt_key, gen)) {
            evicted = true;
        }
    } else if (part == UN_CS || part == UN_CLEAR || part == UN_RESOLVE) {
        evicted = o2n_repeat_seen(&g_rep, part_key(rs, part, pl), gen);
    }
    if (!evicted) {
        return;
    }
    if (!g_un_evicted++) {
        O2N_INFO("NVN: present gate: the %u keys of work that shown frames repeat fill their "
                 "table, and one of the last shown frame had to go: frames not shown may now run "
                 "work they could leave out (the present gate summary counts this)",
                 O2N_REPEAT_SLOTS);
    }
}

/* New work, which frames not shown run even with present_gate_keep: a pass or
   texture clear that was in none of the last UNSHOWN_NEW shown frames, nor in
   the frames not shown before each of them. Some textures are drawn once and
   then read for a while; left out, old memory would be on the screen. What
   comes in every frame, or in every frame not shown, is new once only.
     Passes go by their targets here (pass.rt_key), not the viewport: a shadow map
   drawn at a viewport that moves would look new in every frame. Window
   textures never count as new: the game takes them in turn, so theirs would
   as well. Neither does compute, which present_gate_keep decides alone: it
   may read targets that a frame not shown has not made. */
#define UNSHOWN_NEW_KEYS 64u
static O2nRepeat g_rep_un; /* what frames not shown did, by the shown frame after them */
/* The new keys of this group of frames not shown: they stay new to its end,
   as a pass may be drawn at several viewports. */
static struct {
    uint64_t key[UNSHOWN_NEW_KEYS];
    uint32_t n, gen;
} g_un_new;
static uint64_t g_un_new_full; /* new keys past UNSHOWN_NEW_KEYS in a group */

/* Is key new work? shown is the table shown frames mark it in. The key counts
   as done by this group from here on. */
static bool unshown_new(const O2nRepeat *shown, uint64_t key)
{
    const uint32_t gen = g_shown_gen + 1;
    if (g_un_new.gen != gen) {
        g_un_new.gen = gen;
        g_un_new.n = 0;
    }
    for (uint32_t i = 0; i < g_un_new.n; i++) {
        if (g_un_new.key[i] == key) {
            return true;
        }
    }
    const bool in_shown = o2n_repeat_age(shown, key, g_shown_gen) <= UNSHOWN_NEW;
    const bool in_unshown = !in_shown && o2n_repeat_age(&g_rep_un, key, gen) <= UNSHOWN_NEW;
    (void)o2n_repeat_seen(&g_rep_un, key, gen);
    if (in_shown || in_unshown) {
        return false;
    }
    if (g_un_new.n < UNSHOWN_NEW_KEYS) {
        g_un_new.key[g_un_new.n++] = key;
    } else {
        g_un_new_full++;
    }
    return true;
}

static bool pass_into_window(const RecRenderTargets *r)
{
    bool into = window_tex(r->depth.tex);
    for (uint32_t i = 0; !into && i < 8 && i < r->ncolor; i++) {
        into = window_tex(r->color[i].tex);
    }
    return into;
}

static bool key_kept(uint64_t key)
{
    for (uint32_t i = 0; i < g_nvn_gate.nkeep; i++) {
        if (g_nvn_gate.keep[i] == key) {
            return true;
        }
    }
    return false;
}

/* Has slot's program a shader of present_gate_keep? Every draw of a frame not
   shown asks, so the answer is kept with the program until it is loaded again
   (pg_keep: 0 not asked, 1 yes, 2 no). */
static bool prog_kept(uint32_t slot)
{
    enum { NOT_ASKED, KEPT, NOT_KEPT };
    NvnProgHost *const p = nvn_prog_host(slot);
    if (!p || p->state != 1) {
        return false;
    }
    if (p->pg_keep == NOT_ASKED) {
        uint32_t i = 0;
        while (i < p->n && !(p->sh[i] && key_kept(p->sh[i]->key))) {
            i++;
        }
        p->pg_keep = i < p->n ? KEPT : NOT_KEPT;
    }
    return p->pg_keep == KEPT;
}

/* The programs bound now: the vertex stage's, and then the pixel shader's. */
static bool keep_draw(const NvnReplayState *rs)
{
    return prog_kept(rs->prog.gfx[DkStage_Vertex]) || prog_kept(rs->prog.gfx[DkStage_Fragment]);
}

/* rs->pass.gen of a pass decided in this group of frames not shown. */
static uint32_t pass_gen_unshown(void)
{
    return g_shown_gen | 0x80000000u;
}

/* Called at the first record of a pass while present_gate_keep is on and the
   frame is not shown. The pass is dropped only if the last shown frame drew
   into the same targets and it is nothing new. A pass that shown frames do
   not repeat has to run: the game may assemble a picture over several frames
   and use it for a long time. */
static bool keep_pass_drops(const NvnReplayState *rs)
{
    const bool window = pass_into_window(&rs->rt.last);
    if (!window && unshown_new(&g_rep_rt, rs->pass.rt_key)) {
        unshown_note_new(pass_tex(&rs->rt.last), false, rs);
        return false;
    }
    const bool alone = !window && !o2n_repeat_streak(&g_rep_rt, rs->pass.rt_key, g_shown_gen);
    /* Work that the last shown frame did not do is named, run or not: it may
       be done once only, and then it is lost, as with a game's own frame
       skip. At the start all of it is new. */
    if (g_shown_gen >= UNSHOWN_WARM &&
        (alone || !o2n_repeat_streak(&g_rep, rs->pass.key, g_shown_gen))) {
        unshown_note_pass(rs, alone);
    }
    return !alone;
}

/* present_gate_keep: of the work above a frame not shown does the dispatches
   and draws of the kept shaders and new work. Those shaders are for what
   cannot wait for a shown frame: a font cache built by compute (each glyph
   once, in the frame that first shows it), blend shapes (made when a model's
   weights change). A kept draw's pass goes without its clears, so it should
   fill its target, like a movie frame converted from YUV planes. */
static bool unshown_keep_drops(NvnReplayState *rs, uint32_t part, uint32_t op, const void *pl)
{
    bool drop = true;
    switch (part) {
    case UN_CS: {
        const uint64_t shader = cs_key(rs);
        drop = !shader || !key_kept(shader);
        if (drop) {
            unshown_note_cs(shader);
        }
        break;
    }
    case UN_CLEAR: {
        const uint64_t key = part_key(rs, UN_CLEAR, pl);
        const uint32_t tex = ((const RecClearTex *)pl)->dst.tex;
        drop = window_tex(tex) || !unshown_new(&g_rep, key);
        if (!drop) {
            unshown_note_new(tex, true, rs);
        } else if (g_shown_gen >= UNSHOWN_WARM && !o2n_repeat_streak(&g_rep, key, g_shown_gen)) {
            unshown_note_clear(tex, false);
        }
        break;
    }
    case UN_PASS:
        if (op != OP_CLEAR_COLOR && op != OP_CLEAR_DS && op != OP_COUNTER && keep_draw(rs)) {
            g_un_ran[UN_DRAW]++;
            return false;
        }
        if (rs->pass.gen == pass_gen_unshown()) {
            return rs->pass.drop;
        }
        rs->pass.gen = pass_gen_unshown();
        rs->pass.drop = drop = keep_pass_drops(rs);
        break;
    default: /* resolves and buffer clears */
        break;
    }
    (drop ? g_un_dropped : g_un_ran)[part]++;
    return drop;
}

/* Does a frame not shown leave this record out? */
static bool unshown_drops(NvnReplayState *rs, uint32_t op, const void *pl)
{
    const uint32_t part = un_part(op, pl);
    if (part == UN_KINDS) {
        return false;
    }
    if (g_nvn_gate.nkeep) {
        return unshown_keep_drops(rs, part, op, pl);
    }
    if (part == UN_BUF) {
        g_un_ran[UN_BUF]++;
        return false;
    }
    if (part == UN_PASS && rs->pass.gen == pass_gen_unshown()) {
        return rs->pass.drop;
    }
    const uint64_t key = part == UN_PASS ? rs->pass.key : part_key(rs, part, pl);
    const uint32_t streak = o2n_repeat_streak(&g_rep, key, g_shown_gen);
    const bool drop = streak >= UNSHOWN_EVERY;
    (drop ? g_un_dropped : g_un_ran)[part]++;
    if (part == UN_PASS) {
        rs->pass.gen = pass_gen_unshown();
        rs->pass.drop = drop;
    }
    if (!streak) {
        if (part == UN_PASS) {
            unshown_note_pass(rs, true);
        } else if (part == UN_CLEAR) {
            unshown_note_clear(((const RecClearTex *)pl)->dst.tex, true);
        } else if (part == UN_CS) {
            unshown_note_cs(cs_key(rs));
        }
    }
    return drop;
}

/* Early lists. With one list for a submit the GPU would have nothing to do
   while a frame is replayed, so the replay of a game's submit sends what it
   has after SPLIT_FIRST_TICKS and then every SPLIT_NEXT_TICKS. A list may end
   at any record: deko3d keeps no GPU state in a command buffer, and the GPU's
   own carries over to the queue's next list. While frame pacing times the
   submit, each list has its own end and start timestamps, or the GPU would
   count as busy while it waits for the next one.
     Once the GPU has done all the queue sent (ring_dry), what there is goes
   after SPLIT_DRY_TICKS already; not at once, as each list is a call to the
   GPU driver. */
#define TICKS_OF_US(us) ((us) * 96u / 5u) /* the system tick has 19.2 MHz */
#define SPLIT_DRY_TICKS TICKS_OF_US(300u)
#define SPLIT_FIRST_TICKS TICKS_OF_US(500u)
#define SPLIT_NEXT_TICKS TICKS_OF_US(1500u)
static bool g_split_off;       /* gpu_list_split off */
static bool g_replay_rare_off; /* gpu_replay_rare off */
static bool g_dry_fence_off;   /* gpu_dry_fence off */

BOOT_SWITCH(o2n_nvn_set_list_split, g_split_off)
BOOT_SWITCH(o2n_nvn_set_replay_rare, g_replay_rare_off)
BOOT_SWITCH(o2n_nvn_set_dry_fence, g_dry_fence_off)
