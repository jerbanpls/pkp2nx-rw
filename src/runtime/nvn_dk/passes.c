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

/* A word the GPU has written by now, for the CPU. Everything recorded so far
   is sent and waited for, and a new list begins. False: the CPU cannot see
   the word. */
static bool gpu_word_wait(NvnQueueHost *q, uint64_t gpu, uint32_t *word)
{
    ring_submit(q);
    dkQueueWaitIdle(q->q);
    ring_begin(q);
    const uint8_t *const at = cap_cpu(gpu, sizeof(*word));
    if (!at) {
        return false;
    }
    armDCacheFlush((void *)(uintptr_t)at, sizeof(*word)); /* the pool may be CPU-cached */
    memcpy(word, at, sizeof(*word));
    return true;
}

/* nvnCommandBufferMultiDraw*IndirectCount. The number of draws is in GPU
   memory, and deko3d wants it from the CPU. */
static void op_multi_draw(NvnQueueHost *q, const RecMultiDraw *r)
{
    ONCE("NVN: MultiDraw*IndirectCount makes its queue wait for the GPU each time, as the CPU has "
         "to read the number of draws");
    uint32_t left;
    if (!gpu_word_wait(q, r->count, &left)) {
        ONCE("NVN: MultiDraw*IndirectCount draws nothing: the CPU cannot see the buffer with the "
             "count");
        return;
    }
    left = left < r->max ? left : r->max;
    const bool indexed = r->type != UINT32_MAX;
    const uint32_t packed = (indexed ? 5 : 4) * sizeof(uint32_t); /* a draw's arguments */
    RecDrawIndirect one = {r->prim, r->type, r->ib, r->indirect};
    /* A draw that is refused ends it: the others would be as well. */
    while (left-- && draw_indirect_at(q, indexed, &one)) {
        one.indirect += r->stride ? r->stride : packed;
    }
}

/* The newest event record of each kind a queue has replayed. The watchdog's
   thread reads them: a stuck queue may be waiting for the word named here. */
typedef struct {
    uint64_t gpu, record; /* gpu 0: there was none */
    uint32_t value, mode;
} EventNote;
static struct {
    EventNote wait, signal;
} g_events[NVN_MAX_QUEUES];

/* NVN events are GPU semaphores on the event's word. */
static void op_event(NvnQueueHost *q, const RecEvent *r)
{
    DkVariable word;
    if (!event_word(r->gpu, &word)) {
        ONCE("NVN: no GPU block holds the event at 0x%lx: nothing signals it and nothing waits for "
             "it",
             LU(r->gpu));
        return;
    }
    const EventNote note = {r->gpu, q->records, r->value, r->mode};
    const uint32_t qi = queue_index(q);
    if (r->wait) {
        /* NVNeventWaitMode: 0 equal, 1 greater or equal with wrap. */
        const DkVarCompareOp until =
            note.mode ? DkVarCompareOp_Sequential : DkVarCompareOp_Equal;
        g_events[qi].wait = note;
        q->ev_wait |= 1; /* ring_submit moves it on with the list */
        dkCmdBufWaitVariable(q->cb, &word, until, note.value);
        return;
    }
    g_events[qi].signal = note;
    /* By NVNeventSignalLocation: top, vertex pipe, bottom. */
    static const uint8_t k_place[] = {DkPipelinePos_Top, DkPipelinePos_Rasterizer,
                                      DkPipelinePos_Bottom};
    if (r->loc) {
        compute_wait(q); /* open compute work ends first */
    }
    /* NVNeventSignalMode: 0 write, 1 add. */
    dkCmdBufSignalVariable(q->cb, &word, note.mode ? DkVarOp_Add : DkVarOp_Set, note.value,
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

/* The four sources of a viewport swizzle, a byte each. */
static DkViewportSwizzle swizzle_axes(uint32_t word)
{
    uint8_t from[4];
    memcpy(from, &word, sizeof(from));
    return (DkViewportSwizzle){(DkSwizzle)from[0], (DkSwizzle)from[1], (DkSwizzle)from[2],
                               (DkSwizzle)from[3]};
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
    DkViewportSwizzle all[VIEWPORTS];
    for (uint32_t v = first, end = first + n; v < end; v++) {
        q->rs.view.swizzle[v] = r->words[3 + v - first] & 0x07070707u; /* 3 bits a source */
        all[v] = swizzle_axes(q->rs.view.swizzle[v]);
    }
    dkCmdBufSetViewportSwizzles(q->cb, first, &all[first], n);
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

/* The enables of what a command buffer does, which the replay itself looks
   at (rec_gate), and the condition for its draws. */
static void state_enable(NvnQueueHost *q, const RecWords *r, uint32_t kind, bool on)
{
    if (kind == ST_RENDER_COND) {
        state_cond(q, r);
    } else if (kind == ST_COMPUTE_ENABLE) {
        q->rs.compute_off = !on;
    } else if (kind == ST_COPY_ENABLE) {
        q->rs.copy_off = !on;
    } else {
        q->rs.render_off = !on;
        cond_end(q);
    }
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
    case ST_RENDER_ENABLE: case ST_COMPUTE_ENABLE: case ST_COPY_ENABLE: case ST_RENDER_COND:
        state_enable(q, r, kind, v != 0);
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
   that is whatever each of the last UN_STREAK shown frames did: passes
   (the draws, clears and occlusion counts with the same render targets and
   origin of viewport 0), dispatches (told apart by the shader alone, as a
   grid that follows the scene's size would count from 0 at every resize),
   texture clears and resolves. Everything else runs, since no later frame
   need repeat it: a cache may be filled once, in whatever frame first wants
   a glyph, and some work is done every second frame. If a game swaps targets
   by frame parity and the gate falls in step with it, shown frames never
   repeat a pass and the others draw it; the present gate summary's counts
   tell. */
enum {
    /* Shown frames in a row that did the work, before it may be left out:
       half a second at 60 a second. */
    UN_STREAK = 30,
    /* Shown frames before present_gate_keep names work it leaves out. Until
       then all of it is new, and the lines would go to a loading screen. */
    UN_SETTLED = 300,
    /* Work is new if none of so many frames did it (work_is_new), */
    UN_NEW_SPAN = 8,
    /* and a group of frames not shown can have so many keys of it. */
    UN_NEW_KEYS = 64,
    /* Lines about what those frames do, at most, of each UN_TOLD_*. */
    UN_LINES = 32,
};

/* A record in replay. */
typedef struct {
    uint32_t op, size;
    const void *pl;
} Rec;

/* What shown frames did, by the number of the frame: passes, dispatches,
   clears and resolves; and with present_gate_keep the targets alone they drew
   into (pass.rt_key). */
static struct {
    O2nRepeat work, targets;
    uint64_t lost; /* records whose key pushed out one still needed, since the start */
} g_shown_did;

/* The parts of a frame that is not shown, and what became of their work since
   the last present gate summary. A pass counts when it is decided. */
enum {
    UN_PASS,    /* draws, clears and occlusion counts of the same targets and origin */
    UN_CS,      /* a dispatch */
    UN_CLEAR,   /* of a texture */
    UN_RESOLVE,
    UN_BUF,     /* a clear of a buffer */
    UN_DRAW,    /* a draw of a kept shader */
    UN_PARTS,   /* also: a record that always runs, which is not counted */
};
static struct {
    uint64_t ran, left_out;
} g_un_work[UN_PARTS];

static inline bool un_count(uint32_t part, bool leave_out)
{
    *(leave_out ? &g_un_work[part].left_out : &g_un_work[part].ran) += 1;
    return leave_out;
}

/* What there is a line about already, each thing once. */
enum { UN_TOLD_CS, UN_TOLD_CLEAR, UN_TOLD_PASS, UN_TOLD_NEW, UN_TOLDS };
static struct {
    uint64_t key[UN_LINES];
    uint32_t n;
} g_un_told[UN_TOLDS];

/* The number a line about key would have; 0: it is told, or there is no more
   room. */
static uint32_t un_line_due(uint32_t about, uint64_t key)
{
    uint64_t *const told = g_un_told[about].key;
    const uint32_t n = g_un_told[about].n;
    uint32_t at = 0;
    while (at < n && told[at] != key) {
        at++;
    }
    if (at < n || n == UN_LINES) {
        return 0;
    }
    told[n] = key;
    return g_un_told[about].n = n + 1;
}

/* The texture a pass is named by: colour target 0, else the depth target. */
static uint32_t pass_tex(const RecRenderTargets *r)
{
    return r->ncolor && r->color[0].tex ? r->color[0].tex : r->depth.tex;
}

/* A compute shader that present_gate_keep does not have, or without a list
   one that runs since the last shown frame did not have it. */
static void un_tell_cs(uint64_t shader)
{
    const uint32_t line = un_line_due(UN_TOLD_CS, shader);
    if (line && g_nvn_gate.nkeep) {
        O2N_INFO("NVN: present gate: compute shader %016lx is not in present_gate_keep, so frames "
                 "not shown leave it out (line %u of at most %u)",
                 LU(shader), line, UN_LINES);
    } else if (line) {
        O2N_INFO("NVN: present gate: compute shader %016lx was not in the last frame shown, so it "
                 "runs in those that are not (line %u of at most %u)",
                 LU(shader), line, UN_LINES);
    }
}

/* The clear of a texture that the last shown frame did not clear. */
static void un_tell_clear(const RecClearTex *r, bool leave_out)
{
    const uint32_t slot = r->dst.tex, line = un_line_due(UN_TOLD_CLEAR, slot);
    if (!line) {
        return;
    }
    const TexFacts t = tex_facts(slot);
    O2N_INFO("NVN: present gate: frames not shown %s clears of texture %u (%ux%u, NVN format "
             "0x%x), which the last frame shown did not have (line %u of at most %u)",
             leave_out ? "leave out" : "run", slot, t.w, t.h, t.format, line, UN_LINES);
}

static void un_tell_pass(const NvnReplayState *rs, bool leave_out)
{
    const uint32_t line = un_line_due(UN_TOLD_PASS, rs->pass.key);
    if (!line) {
        return;
    }
    const uint32_t slot = pass_tex(&rs->rt.last);
    const TexFacts t = tex_facts(slot);
    const DkViewport *v = &rs->view.port[0];
    O2N_INFO("NVN: present gate: frames not shown %s the draws into texture %u (%ux%u, NVN format "
             "0x%x, %u colour target(s)) with the viewport %d,%d %dx%d, which the last shown frame "
             "did not have (line %u of at most %u)",
             leave_out ? "leave out" : "run", slot, t.w, t.h, t.format, rs->rt.last.ncolor,
             (int)v->x, (int)v->y, (int)v->width, (int)v->height, line, UN_LINES);
}

/* New work that ran (work_is_new): a clear, or draws into the targets of rs.
   One line for a texture, not for each layer or level: a load can draw a
   great many. */
static void un_tell_new(const NvnReplayState *rs, const RecClearTex *clear)
{
    const uint32_t slot = clear ? clear->dst.tex : pass_tex(&rs->rt.last);
    const uint64_t key = (uint64_t)slot << 1 | (clear != NULL);
    const uint32_t line = g_shown_gen < UN_SETTLED ? 0 : un_line_due(UN_TOLD_NEW, key);
    if (!line) {
        return;
    }
    const TexFacts t = tex_facts(slot);
    O2N_INFO("NVN: present gate: a frame that is not shown does work which the last %u frames did "
             "not: %s texture %u (%ux%u, NVN format 0x%x)%s, shown frame %u (line %u, %u is the "
             "limit)",
             UN_NEW_SPAN, clear ? "a clear of" : "draws into", slot, t.w, t.h, t.format,
             !clear && rs->rt.last.ncolor > 1 ? " and more colour targets" : "", g_shown_gen, line,
             UN_LINES);
}

/* The keys work is known by. Each continues the one it is given, so that a
   list of targets is one key; a start of its own keeps each kind of work
   apart. A target: its texture's slot, as the game keeps those, and where the
   view starts. */
static uint64_t key_target(uint64_t key, const RecTarget *t)
{
    struct {
        uint32_t tex, level, layer;
    } start = {.tex = t->tex};
    if (t->view.set & NVN_VIEW_LEVELS) {
        start.level = t->view.base_level;
    }
    if (t->view.set & NVN_VIEW_LAYERS) {
        start.layer = t->view.min_layer;
    }
    return o2n_repeat_hash(&start, sizeof(start), key);
}

/* Another pass begins, not decided yet: the game bound targets, or (NULL) it
   moved viewport 0. The viewport's size is not in the key, as it may follow
   a resolution controller; the cells of an atlas differ by their origin. */
static void pass_changed(NvnReplayState *rs, const RecRenderTargets *bound)
{
    if (bound) {
        uint64_t key = key_target(bound->ncolor, &bound->depth);
        for (uint32_t i = 0; i < 8 && i < bound->ncolor; i++) {
            key = key_target(key, &bound->color[i]);
        }
        rs->pass.rt_key = key;
    }
    const DkViewport *const v = &rs->view.port[0];
    const float origin[2] = {v->x, v->y};
    rs->pass.key = o2n_repeat_hash(origin, sizeof(origin), rs->pass.rt_key);
    rs->pass.gen = 0;
}

/* The key of the compute shader a dispatch would run, 0 without one. */
static uint64_t dispatch_key(const NvnReplayState *rs)
{
    const NvnShader *const cs = prog_stage_shader(rs->prog.compute, DkStage_Compute);
    return cs ? cs->key : 0;
}

/* Which part of a frame (UN_*) a record is. Of the counters only occlusion
   counts go with their pass; timestamps and the others always run. */
static uint32_t un_part(Rec rec)
{
    switch (rec.op) {
    case OP_CLEAR_COLOR: case OP_CLEAR_DS:
    case OP_DRAW: case OP_DRAW_IDX:
    case OP_DRAW_INDIRECT: case OP_DRAW_IDX_INDIRECT: case OP_MULTI_DRAW_COUNT:
        return UN_PASS;
    case OP_COUNTER: {
        const RecBuffer *const c = rec.pl;
        return c->slot == 1 || c->stage == 0 || c->stage == 16 ? UN_PARTS : UN_PASS;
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
        return UN_PARTS;
    }
}

/* The key of a dispatch, texture clear or resolve. */
static uint64_t part_key(const NvnReplayState *rs, uint32_t part, const void *pl)
{
    switch (part) {
    case UN_CLEAR:
        return key_target(0x54, &((const RecClearTex *)pl)->dst);
    case UN_RESOLVE:
        return key_target(key_target(0x52, &((const RecResolve *)pl)->src),
                          &((const RecResolve *)pl)->dst);
    default: {
        const uint64_t shader = dispatch_key(rs);
        return o2n_repeat_hash(&shader, sizeof(shader), 0x43);
    }
    }
}

/* Notes a pass of shown frame no, once. True: a key still needed is lost. */
static bool shown_pass(NvnReplayState *rs, uint32_t no)
{
    if (rs->pass.gen == no) {
        return false;
    }
    rs->pass.gen = no;
    const bool lost = o2n_repeat_seen(&g_shown_did.work, rs->pass.key, no);
    return (g_nvn_gate.nkeep && o2n_repeat_seen(&g_shown_did.targets, rs->pass.rt_key, no)) ||
           lost;
}

/* A record of a shown frame, with the present gate on: what it does is
   remembered under the number the frame gets at its present. */
static void shown_note(NvnReplayState *rs, Rec rec)
{
    const uint32_t no = g_shown_gen + 1, part = un_part(rec);
    if (part == UN_BUF || part == UN_PARTS) {
        return;
    }
    const bool lost =
        part == UN_PASS ? shown_pass(rs, no)
                        : o2n_repeat_seen(&g_shown_did.work, part_key(rs, part, rec.pl), no);
    if (lost && !g_shown_did.lost++) {
        O2N_INFO("NVN: present gate: the %u keys of work that shown frames repeat fill their "
                 "table, and one of the last shown frame had to go: frames not shown may now run "
                 "work they could leave out (the present gate summary counts this)",
                 O2N_REPEAT_SLOTS);
    }
}

/* New work, which frames not shown run even with present_gate_keep: a pass or
   texture clear that was in none of the last UN_NEW_SPAN shown frames, nor in
   the frames not shown before each of them. Some textures are drawn once and
   then read for a while; left out, old memory would be on the screen. What
   comes in every frame, or in every frame not shown, is new once only.
     Passes go by their targets here (pass.rt_key), not the viewport: a shadow map
   drawn at a viewport that moves would look new in every frame. Window
   textures never count as new: the game takes them in turn, so theirs would
   as well. Neither does compute, which present_gate_keep decides alone: it
   may read targets that a frame not shown has not made. */
static struct {
    O2nRepeat did; /* what frames not shown did, by the shown frame after them */
    /* The new keys of this group of frames not shown: they stay new to its
       end, as a pass may be drawn at several viewports. */
    uint32_t group, n;
    uint64_t key[UN_NEW_KEYS];
    uint64_t past; /* new keys a group had no room for, since the start */
} g_un_new;

/* Is key new work? shown is the table shown frames mark it in. The key counts
   as done by this group from here on. */
static bool work_is_new(const O2nRepeat *shown, uint64_t key)
{
    const uint32_t group = g_shown_gen + 1;
    if (g_un_new.group != group) {
        g_un_new.group = group;
        g_un_new.n = 0;
    }
    const uint64_t *k = g_un_new.key, *const end = k + g_un_new.n;
    while (k < end && *k != key) {
        k++;
    }
    if (k < end) {
        return true;
    }
    const bool known = o2n_repeat_age(shown, key, g_shown_gen) <= UN_NEW_SPAN ||
                       o2n_repeat_age(&g_un_new.did, key, group) <= UN_NEW_SPAN;
    (void)o2n_repeat_seen(&g_un_new.did, key, group);
    if (known) {
        return false;
    }
    if (g_un_new.n == UN_NEW_KEYS) {
        g_un_new.past++; /* new now, but known when it is asked for again */
    } else {
        g_un_new.key[g_un_new.n++] = key;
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

/* Has the program bound at that stage a shader of present_gate_keep? Every
   draw of a frame not shown asks, so the answer stays with the program until
   it is loaded again (NvnProgHost.pg_keep: 0 not asked, 1 yes, 2 no). */
static bool stage_kept(const NvnReplayState *rs, DkStage stage)
{
    NvnProgHost *const p = nvn_prog_host(rs->prog.gfx[stage]);
    const bool loaded = p && p->state == 1;
    if (loaded && !p->pg_keep) {
        bool kept = false;
        for (uint32_t i = 0; i < p->n && !kept; i++) {
            kept = p->sh[i] && key_kept(p->sh[i]->key);
        }
        p->pg_keep = kept ? 1 : 2;
    }
    return loaded && p->pg_keep == 1;
}

static bool draw_kept(const NvnReplayState *rs)
{
    return stage_kept(rs, DkStage_Vertex) || stage_kept(rs, DkStage_Fragment);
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
    if (!window && work_is_new(&g_shown_did.targets, rs->pass.rt_key)) {
        un_tell_new(rs, NULL);
        return false;
    }
    const bool alone =
        !window && !o2n_repeat_streak(&g_shown_did.targets, rs->pass.rt_key, g_shown_gen);
    /* Work that the last shown frame did not do is named, run or not: it may
       be done once only, and then it is lost, as with a game's own frame
       skip. At the start all of it is new. */
    if (g_shown_gen >= UN_SETTLED &&
        (alone || !o2n_repeat_streak(&g_shown_did.work, rs->pass.key, g_shown_gen))) {
        un_tell_pass(rs, !alone);
    }
    return !alone;
}

/* present_gate_keep: of the work above a frame not shown does the dispatches
   and draws of the kept shaders and new work. Those shaders are for what
   cannot wait for a shown frame: a font cache built by compute (each glyph
   once, in the frame that first shows it), blend shapes (made when a model's
   weights change). A kept draw's pass goes without its clears, so it should
   fill its target, like a movie frame converted from YUV planes. */
static bool keep_leaves_out(NvnReplayState *rs, uint32_t part, Rec rec)
{
    if (part == UN_CS) {
        const uint64_t shader = dispatch_key(rs);
        if (shader && key_kept(shader)) {
            return false;
        }
        un_tell_cs(shader);
    } else if (part == UN_CLEAR) {
        const RecClearTex *const r = rec.pl;
        const uint64_t key = part_key(rs, part, r);
        if (!window_tex(r->dst.tex) && work_is_new(&g_shown_did.work, key)) {
            un_tell_new(rs, r);
            return false;
        }
        if (g_shown_gen >= UN_SETTLED &&
            !o2n_repeat_streak(&g_shown_did.work, key, g_shown_gen)) {
            un_tell_clear(r, true);
        }
    } else if (part == UN_PASS) {
        return keep_pass_drops(rs);
    }
    return true; /* resolves and buffer clears as well */
}

/* The same without a list: what each of the last UN_STREAK shown frames did
   is left out. What the last one did not do is named. */
static bool streak_leaves_out(NvnReplayState *rs, uint32_t part, Rec rec)
{
    if (part == UN_BUF) {
        return false;
    }
    const uint64_t key = part == UN_PASS ? rs->pass.key : part_key(rs, part, rec.pl);
    const uint32_t streak = o2n_repeat_streak(&g_shown_did.work, key, g_shown_gen);
    if (!streak) {
        if (part == UN_PASS) {
            un_tell_pass(rs, false);
        } else if (part == UN_CLEAR) {
            un_tell_clear(rec.pl, false);
        } else if (part == UN_CS) {
            un_tell_cs(dispatch_key(rs));
        }
    }
    return streak >= UN_STREAK;
}

static inline bool op_draws(uint32_t op)
{
    return op != OP_CLEAR_COLOR && op != OP_CLEAR_DS && op != OP_COUNTER;
}

/* Does a frame not shown leave this record out? A pass is decided at its
   first record, and that holds for the rest of it. */
static bool unshown_leaves_out(NvnReplayState *rs, Rec rec)
{
    const bool keep = g_nvn_gate.nkeep != 0;
    const uint32_t part = un_part(rec);
    if (part == UN_PARTS) {
        return false;
    }
    if (part == UN_PASS) {
        if (keep && op_draws(rec.op) && draw_kept(rs)) {
            return un_count(UN_DRAW, false);
        }
        if (rs->pass.gen == pass_gen_unshown()) {
            return rs->pass.drop;
        }
        rs->pass.gen = pass_gen_unshown();
    }
    const bool out = keep ? keep_leaves_out(rs, part, rec) : streak_leaves_out(rs, part, rec);
    if (part == UN_PASS) {
        rs->pass.drop = out;
    }
    return un_count(part, out);
}

/* Early lists. With one list for a submit the GPU would have nothing to do
   while a frame is replayed, so the replay of a game's submit sends what it
   has after SPLIT_FIRST and then every SPLIT_NEXT. A list may end at any
   record: deko3d keeps no GPU state in a command buffer, and the GPU's own
   carries over to the queue's next list. While frame pacing times the submit,
   each list has its own end and start timestamps, or the GPU would count as
   busy while it waits for the next one.
     Once the GPU has done all the queue sent (queue_dry), what there is goes
   after SPLIT_DRY already; not at once, as each list is a call to the GPU
   driver. In system ticks, 19.2 of them a microsecond. */
enum {
    SPLIT_DRY = 300 * 96 / 5,
    SPLIT_FIRST = 500 * 96 / 5,
    SPLIT_NEXT = 1500 * 96 / 5,
};

/* What the ini file can turn off in the replay (o2n/config.h); set at boot. */
static struct {
    bool split;     /* gpu_list_split: early lists by time */
    bool dry_fence; /* gpu_dry_fence: queue_dry looks at a fence */
    bool shortcut;  /* gpu_replay_rare: rec_gate only for records that may need it */
} g_replay_off;

BOOT_SWITCH(o2n_nvn_set_list_split, g_replay_off.split)
BOOT_SWITCH(o2n_nvn_set_dry_fence, g_replay_off.dry_fence)
BOOT_SWITCH(o2n_nvn_set_replay_rare, g_replay_off.shortcut)
