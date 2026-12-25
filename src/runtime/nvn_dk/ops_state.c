/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* What the record walk does for diagnostics and the capture arming (g_rx),
   before the record itself; the vertex buffer bindings of an armed draw dump
   go through dd_vb alone (rec_begin). */
static __attribute__((noinline)) void rec_extras(NvnQueueHost *q, uint32_t want, Rec rec)
{
    if (want & RX_FIRST) {
        rx_set(RX_FIRST, false);
        if (!g_cap_image_done) {
            cap_image_start();
        }
    }
    if (want & RX_DD) {
        dd_record(q, rec.op, rec.pl, rec.size);
    } else if (want & RX_DD_VB) {
        dd_vb(q, rec.op, rec.pl);
    }
    if (!(want & RX_DIAG)) {
        return;
    }
    if (g_hl < 3) {
        hl_watch(q, rec.op, rec.pl); /* first: it can begin a capture, or end it */
    }
    if (g_cap_on) {
        cap_record(q, rec.op, rec.pl, rec.size);
    }
    if (g_pass_on) {
        pass_note(q, rec.op, rec.pl);
    }
}

/* deko3d writes all vertex attributes, or streams, at every bind, and nothing
   else touches them on a game's queue. So what this submit sent last needs
   no second bind, and most records are such repeats. Compared as the game
   gave them: n words, and as many as there were. */
static inline bool vertex_repeat(const uint32_t *sent, uint32_t nsent, const uint32_t *words,
                                 uint32_t n)
{
    const bool same = nsent == n && !memcmp(sent, words, n * sizeof(*words));
    *(same ? &g_vs_repeats : &g_vs_sent) += 1;
    return same;
}

/* Vertex attribute state: n words of a record (32 at most). A word without a
   size or type would stop the channel with a method error: it goes out as
   the constant deko3d gives an unused attribute. */
static void attribs_send(NvnReplayState *rs, DkCmdBuf cb, const uint32_t *words, uint32_t n)
{
    n = n > DK_MAX_VERTEX_ATTRIBS ? DK_MAX_VERTEX_ATTRIBS : n;
    if (vertex_repeat(rs->vtx.attr_sent, rs->vtx.nattr_sent, words, n)) {
        return;
    }
    rs->vtx.nattr = rs->vtx.nattr_sent = (uint8_t)n;
    rs->vtx.ok = 0; /* not checked against the buffers yet */
    bool mended = false;
    while (n--) {
        const uint32_t word = words[n];
        rs->vtx.attr_sent[n] = word;
        rs->vtx.attr[n] = o2n_nvn_vattrib_fix(word);
        mended |= o2n_nvn_vattrib_bad(word);
    }
    if (mended) {
        ONCE("NVN: the game describes a vertex attribute with no size or no type (its first word "
             "is 0x%x); it becomes the constant that deko3d has for unused ones",
             words[0]);
    }
    dkCmdBufBindVtxAttribState(cb, (const DkVtxAttribState *)rs->vtx.attr, rs->vtx.nattr);
}

_Static_assert(sizeof(DkBlendState) == sizeof(uint32_t), "held.h: a blend state in a word");
_Static_assert(sizeof(DkColorWriteState) == sizeof(uint32_t), "held.h: all colour masks in one");
_Static_assert(sizeof(DkScissor) == sizeof(((O2nHeld *)0)->scissor_rect[0]), "held.h: a scissor");

/* The records of frames not shown, for the present gate summary: those that
   took the full way, state records held back (o2n/held.h), values of them
   that were sent after all. */
static struct {
    uint64_t full, held, sent;
} g_un_recs;

/* Is a state record held back? Counts it if so. */
static inline bool held_back(bool yes)
{
    g_un_recs.held += yes;
    return yes;
}

static inline void vbuf_send(DkCmdBuf cb, uint32_t slot, uint64_t addr, uint32_t size)
{
    const DkBufExtents e = {addr, size};
    dkCmdBufBindVtxBuffers(cb, slot, &e, 1);
}

static void stencil_send(DkCmdBuf cb, const NvnReplayState *rs, uint32_t face)
{
    dkCmdBufSetStencil(cb, face ? DkFace_Back : DkFace_Front, rs->depth.stencil_mask[face],
                       rs->depth.stencil_ref[face], rs->depth.stencil_vmask[face]);
}

static void blend_send(DkCmdBuf cb, uint32_t target, uint32_t word)
{
    DkBlendState state;
    memcpy(&state, &word, sizeof(state));
    bind_blend(cb, target, &state);
}

static void chmask_send(DkCmdBuf cb, uint32_t masks)
{
    const DkColorWriteState state = {masks};
    dkCmdBufBindColorWriteState(cb, &state);
}

static void depth_bias_send(DkCmdBuf cb, const uint32_t words[3])
{
    float v[3]; /* the record's order: factor, units, clamp as deko3d's 3, 1, 2 */
    memcpy(v, words, sizeof(v));
    dkCmdBufSetDepthBias(cb, v[1], v[2], v[0]);
}

/* The state a frame not shown has held back, each value once, as its record
   would have sent it. Called before a record that may use the state and at
   the submit's end. A mask of o2n/held.h is 0 when its kind is not held. */
static __attribute__((noinline)) void held_send(NvnQueueHost *q)
{
    DkCmdBuf cb = q->cb;
    O2nHeld *const h = &q->rs.held;
    uint32_t sent = 0;
    for (uint32_t m = h->vbuf; m; m &= m - 1, sent++) {
        const uint32_t s = (uint32_t)__builtin_ctz(m);
        vbuf_send(cb, s, h->vbuf_addr[s], h->vbuf_size[s]);
    }
    if (h->held & O2N_HELD_VATTRIB) {
        attribs_send(&q->rs, cb, h->attrib, h->nattrib);
        sent++;
    }
    for (uint32_t m = h->blend; m; m &= m - 1, sent++) {
        const uint32_t t = (uint32_t)__builtin_ctz(m);
        blend_send(cb, t, h->blend_word[t]);
    }
    if (h->held & O2N_HELD_CHMASK) {
        chmask_send(cb, h->chmask);
        sent++;
    }
    for (uint32_t m = h->stencil; m; m &= m - 1, sent++) {
        stencil_send(cb, &q->rs, (uint32_t)__builtin_ctz(m));
    }
    if (h->held & O2N_HELD_DEPTH_BIAS) {
        depth_bias_send(cb, h->depth_bias);
        sent++;
    }
    for (uint32_t m = h->scissor; m; m &= m - 1, sent++) {
        const uint32_t slot = (uint32_t)__builtin_ctz(m), *const v = h->scissor_rect[slot];
        const DkScissor area = {.x = v[0], .y = v[1], .width = v[2], .height = v[3]};
        dkCmdBufSetScissors(cb, slot, &area, 1);
    }
    o2n_held_sent(h);
    g_un_recs.sent += sent;
}

/* What the gate before a record (rec_gate) needs to know of each op: two
   bytes a row.
     In a frame that is not shown (NS_*). It leaves out nearly every draw, but
   its state and binding records, most of the frame, are still replayed. 0 is
   the careful answer: the record may use the GPU's state or does work (a draw
   that runs, a clear, a copy, a barrier, a fence, an event, a target bind),
   so held state goes out first. */
enum {
    NS_WORK = 0,
    /* Only noted; the next draw or dispatch sends it (flush_bindings). */
    NS_BIND,
    /* Held back (o2n/held.h). Allowed because the deko3d call writes whole
       groups of 3D engine registers no other record of the frame reads or
       writes (deko3d 0.5.0, engine_3d.def): vertex buffer start and limit
       0x701 + 4 i and 0x7C0, attributes 0x458..0x477, blend 0x780..0x7BF,
       colour write masks 0x680..0x687, stencil masks and reference
       0x3D5..0x3D7 and 0x4E5..0x4E7, polygon offset 0x55B, 0x56F, 0x61F,
       scissors 0x381 + 4 i. */
    NS_HOLD,
    /* Sent at once, past held state that came earlier: its registers are
       other ones, and its macros read nothing but their own arguments and
       registers (colour, depth and stencil tests, the rasterizer,
       multisample, depth bounds, stream strides and divisors, viewports and
       depth ranges with the runtime's support constants, programs). */
    NS_SET,
    /* OP_STATE: NS_SET or NS_WORK by its tag (state_only). */
    NS_TAGGED,
    /* A draw: NS_WORK, or nothing at all in a pass that is left out. */
    NS_DRAW,
};

/* And the commands SetRenderEnable(FALSE) and the NVN 2 compute and copy
   enables drop (which ones the hardware's render enable covers is not
   known). */
enum { GATE_RENDER = 1, GATE_COMPUTE = 2, GATE_COPY = 4 };

static const struct {
    uint8_t unshown; /* NS_* */
    uint8_t enable;  /* GATE_*: off, and the record does nothing */
} k_op_gate[OP_COUNT] = {
    /* Bindings. */
    [OP_UBO] = {.unshown = NS_BIND},
    [OP_SSBO] = {.unshown = NS_BIND},
    [OP_TEXTURE] = {.unshown = NS_BIND},
    [OP_IMAGE] = {.unshown = NS_BIND},
    [OP_SEP_TEXTURE] = {.unshown = NS_BIND},
    [OP_SEP_SAMPLER] = {.unshown = NS_BIND},
    /* State. */
    [OP_VBUF] = {.unshown = NS_HOLD},
    [OP_VATTRIB] = {.unshown = NS_HOLD},
    [OP_BLEND] = {.unshown = NS_HOLD},
    [OP_CHMASK] = {.unshown = NS_HOLD},
    [OP_STENCIL] = {.unshown = NS_HOLD},
    [OP_POLY_OFFSET] = {.unshown = NS_HOLD},
    [OP_SCISSORS] = {.unshown = NS_HOLD},
    [OP_COLOR] = {.unshown = NS_SET},
    [OP_DEPTH_STENCIL] = {.unshown = NS_SET},
    [OP_POLYGON] = {.unshown = NS_SET},
    [OP_RAST_DISCARD] = {.unshown = NS_SET},
    [OP_MULTISAMPLE] = {.unshown = NS_SET},
    [OP_DEPTH_BOUNDS] = {.unshown = NS_SET},
    [OP_VSTREAM] = {.unshown = NS_SET},
    [OP_VIEWPORTS] = {.unshown = NS_SET},
    [OP_DEPTH_RANGES] = {.unshown = NS_SET},
    [OP_PROGRAM] = {.unshown = NS_SET},
    [OP_STATE] = {.unshown = NS_TAGGED},
    /* Work. */
    [OP_DRAW] = {NS_DRAW, GATE_RENDER},
    [OP_DRAW_IDX] = {NS_DRAW, GATE_RENDER},
    [OP_DRAW_INDIRECT] = {NS_DRAW, GATE_RENDER},
    [OP_DRAW_IDX_INDIRECT] = {NS_DRAW, GATE_RENDER},
    [OP_MULTI_DRAW_COUNT] = {NS_DRAW, GATE_RENDER},
    [OP_CLEAR_COLOR] = {NS_WORK, GATE_RENDER},
    [OP_CLEAR_DS] = {NS_WORK, GATE_RENDER},
    [OP_CLEAR_TEX] = {NS_WORK, GATE_RENDER},
    [OP_DISPATCH] = {NS_WORK, GATE_COMPUTE},
    [OP_DISPATCH_INDIRECT] = {NS_WORK, GATE_COMPUTE},
    [OP_COPY_BUF] = {NS_WORK, GATE_COPY},
    [OP_COPY_B2T] = {NS_WORK, GATE_COPY},
    [OP_COPY_T2B] = {NS_WORK, GATE_COPY},
    [OP_COPY_T2T] = {NS_WORK, GATE_COPY},
    [OP_CLEAR_BUF] = {NS_WORK, GATE_COPY},
};

/* An OP_STATE record that does nothing but set state. The others: a discard,
   a depth resolve, the conservative raster dilate (it waits for idle), the
   render condition and tags not known here. */
static inline bool state_only(const RecWords *r)
{
    const uint32_t work = 1u << ST_DILATE | 1u << ST_DISCARD_COLOR | 1u << ST_DISCARD_DS |
                          1u << ST_RESOLVE_DEPTH;
    if (r->n == 0) {
        return true; /* sends nothing */
    }
    const uint32_t tag = r->words[0];
    return tag >= ST_ALPHA_REF && tag <= ST_PROVOKING && !(work >> tag & 1);
}
_Static_assert(ST_PROVOKING < 32, "state_only keeps the tags in a word");

/* What a record means in a frame not shown, an OP_STATE one by its tag. */
static inline uint32_t unshown_kind(Rec rec)
{
    const uint32_t k = rec.op < OP_COUNT ? k_op_gate[rec.op].unshown : NS_WORK;
    if (k != NS_TAGGED) {
        return k;
    }
    return state_only(rec.pl) ? NS_SET : NS_WORK;
}

/* Past half of the ring a list ends at the next record: it must never come
   round to slices it still uses, which have no fence yet. Lists already
   finished stay valid across dkCmdBufClear. */
static inline bool ring_half(const QueueRing *ring)
{
    return ring->ntouched >= ring->nslices / 2;
}

/* Is an early list due by time (SPLIT_*)? Then the count and the clock go
   on, the clock from before the list ends. */
static bool split_due(SubmitSplit *split, QueueRing *ring, bool unshown)
{
    if (!split->on) {
        return false;
    }
    const uint64_t now = armGetSystemTick(), age = now - split->t0;
    const bool late = age >= (split->n ? SPLIT_NEXT : SPLIT_FIRST);
    const bool idle = !late && age >= SPLIT_DRY && ring->seq && queue_dry(ring);
    if (!late && !idle) {
        return false;
    }
    split->t0 = now;
    split->n++;
    g_split_lists++;
    g_split_dry += idle;
    g_split_lists_un += unshown;
    return true;
}

/* The work between records that need not come at every one: at each 32nd the
   early lists are timed and game threads are served, and a list that has
   used half the ring ends whenever that is seen. */
static __attribute__((noinline)) void rec_between(NvnQueueHost *q)
{
    const uint32_t qi = queue_index(q);
    QueueRing *const ring = &g_rings[qi];
    const bool nth = (q->records & 31) == 0;
    if (nth && split_due(&g_split[qi], ring, q->rs.unshown != 0)) {
        list_early(q);
    }
    if (ring_half(ring)) {
        static uint32_t told;
        list_early(q);
        if (told++ < 4) {
            O2N_INFO("NVN: queue %u: a submit went to the GPU in parts, with over %u KiB of deko3d "
                     "commands",
                     qi + 1, ring->nslices / 2 * RING_SLICE >> 10);
        }
    }
    if (nth) {
        /* A game thread may wait for a call that can go ahead of queued work
           (a texture set-up while a long submit replays): it gets its answer
           within 32 records instead of at the next early list, up to 1.5 ms
           later. With nobody waiting this is one load. */
        (void)o2n_nvn_serve_early();
    }
}

/* Is this record left out: by an enable of the game that is off, or as the
   frame is not shown? One that runs in such a frame may need the state held
   back until now. */
static inline __attribute__((always_inline)) bool rec_left_out(NvnQueueHost *q, uint32_t rx,
                                                               Rec rec)
{
    NvnReplayState *const rs = &q->rs;
    const uint32_t enable = rec.op < OP_COUNT ? k_op_gate[rec.op].enable : 0;
    if (((enable & GATE_RENDER) && rs->render_off) ||
        ((enable & GATE_COMPUTE) && rs->compute_off) || ((enable & GATE_COPY) && rs->copy_off)) {
        return true;
    }
    if (!rs->unshown) {
        if (rs->pgate) {
            shown_note(rs, rec);
        }
        return false;
    }
    const bool out = unshown_leaves_out(rs, rec);
    if (rx & (RX_DD | RX_DD_VB)) {
        dd_gate(q, rec.op, out);
    }
    g_pg_dropped += out;
    if (!out && rs->held.held) {
        const uint32_t kind = unshown_kind(rec);
        if (kind == NS_WORK || kind == NS_DRAW) {
            held_send(q);
        }
    }
    return out;
}

/* The checks that only matter with an armed clear, a render, compute or copy
   enable that is off, the present gate, or a frame not shown. False: the
   record is left out. */
static inline __attribute__((always_inline)) bool rec_gate(NvnQueueHost *q, uint32_t rx,
                                                           Rec rec)
{
    if (g_cs.armed && !cs_keeps(rec.op)) {
        if (rec.op < OP_COUNT) {
            cs_disarm(rec.op);
        }
        o2n_cs_reset(&g_cs);
    }
    if (rec_left_out(q, rx, rec)) {
        /* Also a clear that is left out itself: its values may not be on the
           target. */
        o2n_cs_reset(&g_cs);
        return false;
    }
    return true;
}

/* The work around a record of a frame not shown can mostly be left out: with
   no diagnostics, draw dump or armed clear, and nothing due between records,
   every check of the full way is false or empty for state and bindings
   (unshown_leaves_out lets them through without a side effect) and for a draw
   whose pass has been decided. */
enum { NS_FULL, NS_RUN, NS_LEFT_OUT };
static inline uint32_t un_short(const NvnQueueHost *q, const QueueRing *ring, uint32_t rx,
                                Rec rec)
{
    const NvnReplayState *rs = &q->rs;
    if ((rx & ~RX_FR) || g_cs.armed || (q->records & 31) == 0 || ring_half(ring)) {
        return NS_FULL;
    }
    switch (unshown_kind(rec)) {
    case NS_BIND:
    case NS_HOLD:
    case NS_SET:
        return NS_RUN;
    case NS_DRAW:
        return rs->pass.drop && !rs->render_off &&
                       rs->pass.gen == pass_gen_unshown() &&
                       !(g_nvn_gate.nkeep && draw_kept(rs))
                   ? NS_LEFT_OUT
                   : NS_FULL;
    default:
        return NS_FULL;
    }
}

/* The record now in replay, for the report of a fault in it. */
static inline void rec_running(const NvnQueueHost *q, uint32_t op)
{
    g_rec_op = op;
    g_rec_index = q->records;
}

/* All that comes before a record's own command. False: the record ends here.
   What every record pays is kept to a few loads and tests; the rest is out
   of line or behind one test. */
static inline __attribute__((always_inline)) bool rec_begin(NvnQueueHost *q, Rec rec)
{
    const QueueRing *ring = &g_rings[queue_index(q)];
    const uint32_t rx = RLX(g_rx.bits); /* one set meanwhile can wait for the next record */
    q->records++;
    if (rx & RX_FR) {
        fr_put(q, rec.op, rec.pl, rec.size);
    }
    if (q->rs.unshown) {
        const uint32_t way = un_short(q, ring, rx, rec);
        if (way != NS_FULL) {
            rec_running(q, rec.op);
            g_pg_dropped += way == NS_LEFT_OUT;
            return way == NS_RUN;
        }
    }
    if (rx & RX_SLOW) {
        rec_extras(q, rx, rec);
    } else if ((rx & RX_DD_VB) && (rec.op == OP_VBUF || rec.op == OP_VSTREAM)) {
        dd_vb(q, rec.op, rec.pl);
    }
    rec_running(q, rec.op);
    if (__builtin_expect((q->records & 31) == 0 || ring_half(ring), 0)) {
        rec_between(q);
    }
    /* rs->rare is one word over the flags rec_gate looks at: with none set
       and no clear armed it would find nothing to do. */
    if (__builtin_expect(q->rs.rare != 0 || g_cs.armed || g_replay_off.shortcut, 0)) {
        g_un_recs.full += q->rs.unshown != 0;
        return rec_gate(q, rx, rec);
    }
    return true;
}

/* A stage's resource changed: the next draw (that stage) and the next
   dispatch send their bindings again. */
static inline void stage_changed(NvnReplayState *rs, uint32_t stage)
{
    rs->prog.dirty |= gstage_bit(stage);
    rs->dirty |= NVN_DIRTY_GFX | NVN_DIRTY_COMPUTE;
}

/* The size a target is bound at; if it is not that of the first one
   (g_rt_w, g_rt_h) that is noted. which: as rt_mismatch has it. */
static inline Size2 target_size_check(const RecTarget *t, int which)
{
    Size2 s;
    target_size(t, &s.w, &s.h);
    if (s.w != g_rt_w || s.h != g_rt_h) {
        rt_mismatch(g_rt_w, g_rt_h, s.w, s.h, which);
    }
    return s;
}

/* What the diagnostics and SaltyNX want to know of the targets just bound. */
static inline void targets_sizes(const RecRenderTargets *r, uint32_t n, bool has_depth)
{
    g_rt_scene = n && has_depth;
    target_size(n ? &r->color[0] : &r->depth, &g_rt_w, &g_rt_h);
    for (uint32_t i = 1; i < n; i++) {
        (void)target_size_check(&r->color[i], (int)i);
    }
    /* Alone the depth target is the first, and is its own size. */
    const Size2 depth = has_depth ? target_size_check(&r->depth, -1) : (Size2){0, 0};
    o2n_saltynx_bind(n != 0, depth.w, depth.h);
}

/* The targets just bound: for the fault report, and to be bound again after a
   texture clear, with the generation of each slot (0 the depth target, then
   the colours). n: how many colours were bound. */
static inline void targets_note(NvnQueueHost *q, const RecRenderTargets *r, uint32_t n,
                                bool has_depth)
{
    if (has_depth) {
        wlog_tex(q, W_DEPTH, r->depth.tex, &r->depth.view, NULL);
        depth_seen_note(q, r->depth.tex);
    }
    for (const RecTarget *t = r->color, *const end = t + n; t < end; t++) {
        color_seen_note(q, t->tex, &t->view);
        wlog_tex(q, W_COLOR, t->tex, &t->view, NULL);
        const uint32_t slice = view_slice(t);
        if (slice) { /* o2nCmdBufSetColorTargetLayer binds the slice */
            ONCE_INFO("NVN: the game draws into 3D texture %u, beginning with slice %u (the base "
                      "layer it gave)",
                      t->tex, slice);
        }
    }
    q->rs.rt.last = *r;
    q->rs.rt.set = 1;
    uint32_t *const gen = q->rs.rt.last_gen;
    for (uint32_t i = 0; i < 9; i++) {
        const bool used = !i || i <= r->ncolor;
        const NvnTexHost *const h =
            used ? nvn_tex_host(i ? r->color[i - 1].tex : r->depth.tex) : NULL;
        gen[i] = h ? h->gen : 0;
    }
}

/* The clear skip learns of a bind: other targets end an armed clear. */
static inline void targets_clear_skip(const RecRenderTargets *r)
{
    if (!g_clear_skip) {
        return;
    }
    RecRenderTargets same; /* r as the clear skip compares it */
    cs_targets(r, &same);
    const bool was = g_cs.armed;
    o2n_cs_bind(&g_cs, &same, sizeof(same));
    g_cs_disarm[CS_WHY_BIND] += was && !g_cs.armed;
    g_cs_bound = true;
}

/* Render targets. */
static inline void op_targets(NvnQueueHost *q, const RecRenderTargets *r)
{
    NvnReplayState *rs = &q->rs;
    TargetViews v;
    rt_views(r, &v);
    /* The targets until now were drawn into and others follow with no barrier
       of the game's between, though the draws after may sample what was
       written (a half-size mask, drawn and then read by the scene pass).
       gpu_target_barrier adds what the Switch 1 driver sends for
       ORDER_FRAGMENTS | INVALIDATE_TEXTURE; each one is a full GPU wait. */
    if (rs->rt.written && g_target_barrier) {
        dkCmdBufBarrier(q->cb, DkBarrier_Fragments, DkInvalidateFlags_Image);
        g_tb_added++;
    }
    rs->rt.written = 0;
    rt_bind(q->cb, rs, r, v.list, v.n, v.has_depth ? &v.depth : NULL);
    targets_note(q, r, v.n, v.has_depth);
    pass_changed(rs, r);
    targets_clear_skip(r);
    targets_sizes(r, v.n, v.has_depth);
    fp_bind(q, r, v.n, v.has_depth);
}

static inline void op_viewports(NvnQueueHost *q, const RecFloats *r)
{
    NvnReplayState *rs = &q->rs;
    _Static_assert(offsetof(DkViewport, near) == 4 * sizeof(float), "x, y, width, height first");
    const float *v = r->v;
    for (uint32_t i = r->first, end = r->first + r->n; i < end && i < 16; i++, v += 4) {
        memcpy(&rs->view.port[i], v, 4 * sizeof(float)); /* the depth range stays */
        rs->view.port_set |= (uint16_t)(1u << i);
        o2n_saltynx_viewport(v[0], v[1], v[2], v[3]);
    }
    dkCmdBufSetViewports(q->cb, r->first, &rs->view.port[r->first], r->n);
    if (r->first != 0) {
        return;
    }
    const float w = rs->view.port[0].width, h = rs->view.port[0].height;
    if (r->n) {
        vp_seen((uint32_t)w, (uint32_t)h);
        pass_changed(rs, NULL);
    }
    if (g_support && w > 0 && h > 0) {
        const float scale[8] = {2.0f / w, 2.0f / h, 1.0f, 0.0f, w, h, 1.0f, 0.0f};
        dkCmdBufPushConstants(q->cb, dkMemBlockGetGpuAddr(g_support), SUPPORT_SIZE, 0x90,
                              sizeof(scale), scale);
    }
}

static inline void op_depth_ranges(NvnQueueHost *q, const RecFloats *r)
{
    NvnReplayState *rs = &q->rs;
    const float *v = r->v;
    for (uint32_t i = r->first, end = r->first + r->n; i < end && i < 16; i++, v += 2) {
        rs->view.port[i].near = v[0];
        rs->view.port[i].far = v[1];
    }
    dkCmdBufSetViewports(q->cb, r->first, &rs->view.port[r->first], r->n);
}

/* NVN's numbers are signed and deko3d's are not: below 0 is 0. */
static inline DkScissor scissor_from(const int32_t v[4])
{
#define SIDE(i) (v[i] > 0 ? (uint32_t)v[i] : 0)
    return (DkScissor){.x = SIDE(0), .y = SIDE(1), .width = SIDE(2), .height = SIDE(3)};
#undef SIDE
}

/* Scissors, 16 at most. SaltyNX is told what the game gave. */
static inline __attribute__((always_inline)) void op_scissors(NvnQueueHost *q, const RecInts *r)
{
    enum { SLOTS = sizeof(q->rs.view.scissor) / sizeof(q->rs.view.scissor[0]) };
    NvnReplayState *const rs = &q->rs;
    const uint32_t first = r->first, n = r->n < SLOTS ? r->n : SLOTS;
    DkScissor areas[SLOTS];
    for (uint32_t i = 0; i < n; i++) {
        const int32_t *const v = &r->v[4 * i];
        o2n_saltynx_scissor(v[0], v[1], v[2], v[3]);
        areas[i] = scissor_from(v);
    }
    if (first < SLOTS) {
        const uint32_t room = SLOTS - first;
        memcpy(&rs->view.scissor[first], areas, (n < room ? n : room) * sizeof(areas[0]));
    }
    const uint32_t(*const words)[4] = (const void *)areas; /* as held.h has them */
    if (!held_back(rs->unshown && o2n_held_scissors(&rs->held, first, words, n))) {
        if (rs->unshown && rs->held.held) {
            held_send(q); /* past the slots that can be held: in the game's order */
        }
        dkCmdBufSetScissors(q->cb, first, areas, n);
    }
    if (!first && n) {
        g_cs_scissor = true;
        rs->view.scissor0_set = 1;
        rs->view.scissor0 = areas[0];
    }
}

/* A clear of the bound targets is next. values, n words, is what the clear
   skip compares: the kind first (cs_keeps knows 2 as the depth and stencil
   clear). False: a repeat, which can be left out. */
static inline bool target_clear(NvnQueueHost *q, const uint32_t *values, uint32_t n)
{
    q->rs.rt.written = 1;
    fp_note(q, false);
    return !cs_repeat(&q->rs, values, n);
}

static inline void op_clear_color(NvnQueueHost *q, const RecClearColor *r)
{
    const uint32_t mask = r->mask & 0xF;
    const uint32_t values[7] = {1,          r->index,   mask,      r->rgba[0],
                                r->rgba[1], r->rgba[2], r->rgba[3]};
    if (target_clear(q, values, 7)) {
        dkCmdBufClearColor(q->cb, r->index, mask, r->rgba);
    }
}

static inline void op_clear_ds(NvnQueueHost *q, const RecClearDs *r)
{
    const bool depth = r->depth_mask != 0;
    const uint8_t stencil = (uint8_t)r->stencil, smask = (uint8_t)r->stencil_mask;
    uint32_t values[5] = {2, 0, depth, stencil, smask};
    memcpy(&values[1], &r->depth, sizeof(values[1]));
    if (target_clear(q, values, 5)) {
        dkCmdBufClearDepthStencil(q->cb, depth, r->depth, smask, stencil);
    }
}

static inline void op_buffer(NvnReplayState *rs, uint32_t op, const RecBuffer *r)
{
    const uint32_t stage = r->stage, slot = r->slot;
    if (stage >= NVN_STAGES || slot >= 16) {
        return;
    }
    uint64_t *const range = op == OP_UBO ? rs->bound.ubo[stage][slot] : rs->bound.ssbo[stage][slot];
    range[0] = r->addr;
    range[1] = r->size;
    stage_changed(rs, stage);
}

/* Push constants. A draw's go out at once, into the queue's own block; a
   dispatch's wait for it (emit_compute), as the group they go into may still
   be read by the last one. */
static inline void op_push_const(NvnQueueHost *q, const RecPush *r)
{
    NvnReplayState *const rs = &q->rs;
    if (!r->compute) {
        if (rs->own.gpu) {
            dkCmdBufPushConstants(q->cb, rs->own.gpu + PUSH_GFX_BASE, O2N_PUSH_GROUP, r->offset,
                                  r->size, r->data);
        }
        return;
    }
    memcpy(&rs->own.push_cs[r->offset], r->data, r->size);
    rs->dirty |= NVN_DIRTY_COMPUTE;
}

/* Texture and image handles; each also is a row of the driver's bank 2. */
static inline void op_handle(NvnReplayState *rs, uint32_t op, const RecHandle *r)
{
    const uint32_t st = r->stage, s = r->slot;
    if (st >= NVN_STAGES) {
        return;
    }
    const bool image = op == OP_IMAGE;
    if (op == OP_SEP_TEXTURE || op == OP_SEP_SAMPLER) {
        const bool sampler = op == OP_SEP_SAMPLER;
        if (s >= O2N_PACK_C2_SEP_SLOTS) {
            return;
        }
        (sampler ? rs->bound.sep_samp : rs->bound.sep_tex)[st][s] = (uint32_t)r->handle;
        c2_touch(rs, st, (sampler ? O2N_PACK_C2_SEPSAMP : O2N_PACK_C2_SEPTEX) + 8 * s);
    } else if (s < (image ? 8 : 32)) {
        (image ? rs->bound.img[st] : rs->bound.tex[st])[s] = r->handle;
        c2_touch(rs, st, (image ? O2N_PACK_C2_IMG : O2N_PACK_C2_TEX) + 8 * s);
    }
    stage_changed(rs, st); /* also for a slot there is none of */
}

static inline void op_vbuf(NvnQueueHost *q, const RecBuffer *r)
{
    NvnReplayState *const rs = &q->rs;
    const uint32_t slot = r->slot, size = (uint32_t)r->size;
    if (slot >= 16) {
        return;
    }
    note_uncached_buf(r->addr, 1, "vertex");
    if (held_back(rs->unshown)) {
        o2n_held_vbuf(&rs->held, slot, r->addr, size);
        return;
    }
    vbuf_send(q->cb, slot, r->addr, size);
    rs->vtx.addr[slot] = r->addr;
    rs->vtx.ok &= r->addr != 0;
}

/* Stream strides and divisors, two words each. */
static inline void op_vstream(NvnQueueHost *q, const RecWords *r)
{
    NvnReplayState *rs = &q->rs;
    const uint32_t n = r->n < 16 ? r->n : 16;
    if (vertex_repeat(rs->vtx.stream_sent, 2u * rs->vtx.nstream_sent, r->words, 2 * n)) {
        return;
    }
    rs->vtx.nstream_sent = (uint8_t)n;
    memcpy(rs->vtx.stream_sent, r->words, 2 * n * sizeof(r->words[0]));
    dkCmdBufBindVtxBufferState(q->cb, (const DkVtxBufferState *)r->words, n);
}

static inline void op_blend(NvnQueueHost *q, const RecWords *r)
{
    const uint32_t target = r->words[0] & 7;
    if (held_back(q->rs.unshown)) {
        o2n_held_blend(&q->rs.held, target, r->words[1]);
    } else {
        blend_send(q->cb, target, r->words[1]);
    }
}

static inline void op_chmask(NvnQueueHost *q, const RecWords *r)
{
    if (held_back(q->rs.unshown)) {
        o2n_held_chmask(&q->rs.held, r->words[0]);
    } else {
        chmask_send(q->cb, r->words[0]);
    }
}

static inline void op_depth_stencil(NvnQueueHost *q, const RecWords *r)
{
    NvnReplayState *rs = &q->rs;
    _Static_assert(sizeof(rs->depth.state) == 8, "two words");
    memcpy(&rs->depth.state, r->words, sizeof(rs->depth.state));
    rs->depth.set = 1;
    dkCmdBufBindDepthStencilState(q->cb, &rs->depth.state);
}

/* Polygon state: the four fields of the Switch 2 layout (nvn_abi.h). The
   other bits may hold anything (a state the game never set); a stray fill
   rectangle bit would draw triangles as their bounding boxes. Polygon mode 3
   is fill rectangle, for which the Switch 2 driver sets that bit and Fill. */
static inline void op_polygon(NvnQueueHost *q, const RecWords *r)
{
    const uint32_t w = r->words[0], mode = w >> 3 & 3;
    const bool rects = mode == 3;
    const DkPolygonMode pm = rects ? DkPolygonMode_Fill : (DkPolygonMode)mode;
    DkRasterizerState *s = &q->rs.rast.state;
    dkRasterizerStateDefaults(s);
    s->cullMode = (DkFace)(w & 3);
    s->frontFace = (DkFrontFace)(w >> 2 & 1);
    s->fillRectangleEnable = rects;
    s->polygonModeFront = pm;
    s->polygonModeBack = pm;
    s->depthBiasEnableMask = w >> 15 & 7;
    rast_bind(q->cb, &q->rs);
}

/* n samples as a mode, the largest that fits; fewer than 2: none. */
static DkMsMode ms_mode(uint32_t n, DkMsMode none)
{
    return n >= 8 ? DkMsMode_8x : n >= 4 ? DkMsMode_4x : n >= 2 ? DkMsMode_2x : none;
}

/* The record is NVN's state, which has the alignment of a word only here.
   What it has no setting for keeps deko3d's default, and its fields are cut
   to deko3d's bits. */
static __attribute__((noinline)) void op_multisample(NvnQueueHost *q, const RecWords *r)
{
    NvnMultisampleState nvn;
    memcpy(&nvn, r->words, sizeof(nvn));
    if (nvn.raster_samples > 8) {
        ONCE("NVN: the game wants %u raster samples, more than the 8 of deko3d",
             nvn.raster_samples);
    }
    const DkMsMode colour = ms_mode(nvn.samples, DkMsMode_1x);
    DkMultisampleState state;
    dkMultisampleStateDefaults(&state);
    state.mode = colour;
    /* NVN SetRasterSamples: more coverage samples than the target has colour
       samples; 0 is the target's own count. */
    state.rasterizerMode = nvn.enable ? ms_mode(nvn.raster_samples, colour) : DkMsMode_1x;
    state.coverageModulation = (DkCoverageModulation)(nvn.coverage_modulation & 3);
    state.coverageToColorEnable = (nvn.coverage_to_color & NVN_MS_COV2COLOR_ON) != 0;
    state.coverageToColorOutput = nvn.coverage_to_color & 7;
    state.alphaToCoverageDither = nvn.a2c_dither;
    state.alphaToCoverageEnable = nvn.alpha_to_coverage;
    dkCmdBufBindMultisampleState(q->cb, &state);
}
