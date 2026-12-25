/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* What the record walk does for diagnostics and the capture arming (g_rx),
   before the record itself; the vertex buffer bindings of an armed draw dump
   go through dd_vb alone (rec_begin). */
static __attribute__((noinline)) void rec_extras(NvnQueueHost *q, uint32_t want, uint32_t op,
                                                 const void *pl, uint32_t size)
{
    const bool first_image = want & RX_FIRST;
    if (first_image) {
        rx_set(RX_FIRST, false);
    }
    if (first_image && !g_cap_image_done) {
        cap_image_start();
    }
    if (want & RX_DD) {
        dd_record(q, op, pl, size);
    } else if (want & RX_DD_VB) {
        dd_vb(q, op, pl);
    }
    if (want & RX_DIAG) {
        /* In this order: the watch can change whether a capture runs. */
        const bool watch = g_hl < 3;
        if (watch) {
            hl_watch(q, op, pl);
        }
        const bool capture = g_cap_on;
        if (capture) {
            cap_record(q, op, pl, size);
        }
        const bool passes = g_pass_on;
        if (passes) {
            pass_note(q, op, pl);
        }
    }
}

/* Vertex attribute state: n words of a record (32 at most). deko3d writes
   all 32 attributes at every bind and nothing else touches them on a game's
   queue, so the state this submit sent last needs no second bind, and most
   records are such repeats. A word without a size or type would stop the
   channel with a method error: it goes out as the constant deko3d gives an
   unused attribute. */
static void vattrib_bind(NvnReplayState *rs, DkCmdBuf cb, const uint32_t *words, uint32_t n)
{
    n = n > DK_MAX_VERTEX_ATTRIBS ? DK_MAX_VERTEX_ATTRIBS : n;
    const size_t bytes = n * sizeof(words[0]);
    if (rs->vtx.nattr_sent == n && memcmp(rs->vtx.attr_sent, words, bytes) == 0) {
        g_vs_repeats++;
        return;
    }
    g_vs_sent++;
    memcpy(rs->vtx.attr_sent, words, bytes);
    rs->vtx.nattr_sent = (uint8_t)n;
    bool bad = false;
    for (uint32_t i = 0; i < n; i++) {
        bad |= o2n_nvn_vattrib_bad(words[i]) != 0;
        rs->vtx.attr[i] = o2n_nvn_vattrib_fix(words[i]);
    }
    rs->vtx.nattr = n;
    rs->vtx.ok = 0;
    if (bad) {
        ONCE("NVN: the game describes a vertex attribute with no size or no type (its first word "
             "is 0x%x); it becomes the constant that deko3d has for unused ones",
             words[0]);
    }
    dkCmdBufBindVtxAttribState(cb, (const DkVtxAttribState *)rs->vtx.attr, n);
}

_Static_assert(sizeof(DkBlendState) == sizeof(uint32_t) &&
                   sizeof(DkColorWriteState) == sizeof(uint32_t) &&
                   sizeof(DkScissor) == 4 * sizeof(uint32_t),
               "held.h stores these as words");

/* For the present gate summary, frames not shown: records that took the full
   way, state records held back (o2n/held.h), values sent for them. */
static uint64_t g_un_full, g_held_recs, g_held_sent;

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
        vattrib_bind(&q->rs, cb, h->attrib, h->nattrib);
        sent++;
    }
    for (uint32_t m = h->blend; m; m &= m - 1, sent++) {
        const uint32_t t = (uint32_t)__builtin_ctz(m);
        DkBlendState state;
        _Static_assert(sizeof(state) <= sizeof(h->blend_word[t]), "a blend state in its word");
        memcpy(&state, &h->blend_word[t], sizeof(state));
        bind_blend(cb, t, &state);
    }
    if (h->held & O2N_HELD_CHMASK) {
        const DkColorWriteState w = {h->chmask};
        dkCmdBufBindColorWriteState(cb, &w);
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
        const uint32_t s = (uint32_t)__builtin_ctz(m);
        DkScissor sc;
        memcpy(&sc, h->scissor_rect[s], sizeof(sc));
        dkCmdBufSetScissors(cb, s, &sc, 1);
    }
    g_held_sent += sent;
    o2n_held_sent(h);
}

/* A frame that is not shown leaves out nearly every draw, but its state and
   binding records, most of the frame, are still replayed. This table says
   what each kind of record means there. 0 is the careful answer: the record
   may use the GPU's state or does work (a draw that runs, a clear, a copy, a
   barrier, a fence, an event, a target bind), so held state goes out first. */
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
static const uint8_t k_un_kind[OP_COUNT] = {
    [OP_UBO] = NS_BIND,
    [OP_SSBO] = NS_BIND,
    [OP_TEXTURE] = NS_BIND,
    [OP_IMAGE] = NS_BIND,
    [OP_SEP_TEXTURE] = NS_BIND,
    [OP_SEP_SAMPLER] = NS_BIND,

    [OP_VBUF] = NS_HOLD,
    [OP_VATTRIB] = NS_HOLD,
    [OP_BLEND] = NS_HOLD,
    [OP_CHMASK] = NS_HOLD,
    [OP_STENCIL] = NS_HOLD,
    [OP_POLY_OFFSET] = NS_HOLD,
    [OP_SCISSORS] = NS_HOLD,

    [OP_COLOR] = NS_SET,
    [OP_DEPTH_STENCIL] = NS_SET,
    [OP_POLYGON] = NS_SET,
    [OP_RAST_DISCARD] = NS_SET,
    [OP_MULTISAMPLE] = NS_SET,
    [OP_DEPTH_BOUNDS] = NS_SET,
    [OP_VSTREAM] = NS_SET,
    [OP_VIEWPORTS] = NS_SET,
    [OP_DEPTH_RANGES] = NS_SET,
    [OP_PROGRAM] = NS_SET,

    [OP_STATE] = NS_TAGGED,

    [OP_DRAW] = NS_DRAW,
    [OP_DRAW_IDX] = NS_DRAW,
    [OP_DRAW_INDIRECT] = NS_DRAW,
    [OP_DRAW_IDX_INDIRECT] = NS_DRAW,
    [OP_MULTI_DRAW_COUNT] = NS_DRAW,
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

/* The kind of a record, an OP_STATE one by its tag. */
static inline uint32_t un_kind(uint32_t op, const void *pl)
{
    uint32_t k = op < OP_COUNT ? k_un_kind[op] : NS_WORK;
    if (k == NS_TAGGED) {
        k = state_only(pl) ? NS_SET : NS_WORK;
    }
    return k;
}

/* The commands SetRenderEnable(FALSE) and the NVN 2 compute and copy enables
   drop: a bit of rec_gate's mask for each op (which commands the hardware's
   render enable covers is not known). */
enum { GATE_RENDER = 1, GATE_COMPUTE = 2, GATE_COPY = 4 };
static const uint8_t k_gate[OP_COUNT] = {
    [OP_CLEAR_COLOR] = GATE_RENDER,
    [OP_CLEAR_DS] = GATE_RENDER,
    [OP_CLEAR_TEX] = GATE_RENDER,
    [OP_DRAW] = GATE_RENDER,
    [OP_DRAW_IDX] = GATE_RENDER,
    [OP_DRAW_INDIRECT] = GATE_RENDER,
    [OP_DRAW_IDX_INDIRECT] = GATE_RENDER,
    [OP_MULTI_DRAW_COUNT] = GATE_RENDER,
    [OP_DISPATCH] = GATE_COMPUTE,
    [OP_DISPATCH_INDIRECT] = GATE_COMPUTE,
    [OP_COPY_BUF] = GATE_COPY,
    [OP_COPY_B2T] = GATE_COPY,
    [OP_COPY_T2B] = GATE_COPY,
    [OP_COPY_T2T] = GATE_COPY,
    [OP_CLEAR_BUF] = GATE_COPY,
};

/* Past half of the ring a list ends at the next record: it must never come
   round to slices it still uses, which have no fence yet. Lists already
   finished stay valid across dkCmdBufClear. */
static inline bool ring_half(const QueueRing *ring)
{
    return ring->ntouched >= ring->nslices / 2;
}

/* The work between records that need not come at every one: at each 32nd the
   early lists are timed and game threads are served, and a list that has
   used half the ring ends whenever that is seen. */
static __attribute__((noinline)) void rec_between(NvnQueueHost *q)
{
    const uint32_t qi = (uint32_t)(q - g_nvn.queues);
    QueueRing *ring = &g_rings[qi];
    const bool nth = (q->records & 31) == 0;
    if (nth && g_split[qi].on) {
        const uint64_t now = armGetSystemTick(), age = now - g_split[qi].t0;
        const uint64_t limit = g_split[qi].n ? SPLIT_NEXT_TICKS : SPLIT_FIRST_TICKS;
        const bool idle_gpu =
            age < limit && age >= SPLIT_DRY_TICKS && ring->seq && ring_dry(ring);
        if (age >= limit || idle_gpu) {
            g_split_lists++;
            g_split_lists_un += q->rs.unshown != 0;
            g_split_dry += idle_gpu;
            list_split(q);
            g_split[qi].n++;
            g_split[qi].t0 = now;
        }
    }
    if (ring_half(ring)) {
        static uint32_t told;
        list_split(q);
        if (told++ < 4) {
            O2N_INFO("NVN: queue %u: a submit went to the GPU in parts, with over %u KiB of deko3d "
                     "commands",
                     qi + 1, ring->nslices / 2 * RING_SLICE >> 10);
        }
    }
    /* A game thread may wait for a call that can go ahead of queued work (a
       texture set-up while a long submit replays): it gets its answer within
       32 records instead of at the next early list, up to 1.5 ms later. With
       nobody waiting this is one load. */
    if (nth) {
        (void)o2n_nvn_serve_early();
    }
}

/* The checks that only matter with an armed clear, a render, compute or copy
   enable that is off, the present gate, or a frame not shown. False: the
   record is left out. */
static inline __attribute__((always_inline)) bool rec_gate(NvnQueueHost *q, uint32_t rx,
                                                           uint32_t op, const void *pl)
{
    NvnReplayState *const rs = &q->rs;
    if (g_cs.armed && !cs_keeps(op)) {
        if (op < OP_COUNT) {
            g_cs_disarm[op]++;
        }
        o2n_cs_reset(&g_cs);
    }
    const uint32_t off = (rs->render_off ? GATE_RENDER : 0) |
                         (rs->compute_off ? GATE_COMPUTE : 0) | (rs->copy_off ? GATE_COPY : 0);
    if (op < OP_COUNT && (k_gate[op] & off)) {
        o2n_cs_reset(&g_cs);
        return false;
    }
    if (!rs->unshown) {
        if (rs->pgate) {
            unshown_mark(rs, op, pl);
        }
        return true;
    }
    const bool drop = unshown_drops(rs, op, pl);
    if (rx & RX_DD) {
        dd_gate(q, op, drop);
    }
    if (drop) {
        g_pg_dropped++;
        o2n_cs_reset(&g_cs);
        return false;
    }
    if (rs->held.held) {
        const uint32_t k = un_kind(op, pl);
        if (k == NS_WORK || k == NS_DRAW) {
            held_send(q);
        }
    }
    return true;
}

/* The work around a record of a frame not shown can mostly be left out: with
   no diagnostics, draw dump or armed clear, and nothing due between records,
   every check of the full way is false or empty for state and bindings
   (unshown_drops lets them through without a side effect) and for a draw
   whose pass has been decided. */
enum { NS_FULL, NS_RUN, NS_LEFT_OUT };
static inline uint32_t un_short(const NvnQueueHost *q, const QueueRing *ring, uint32_t rx,
                                uint32_t op, const void *pl)
{
    const NvnReplayState *rs = &q->rs;
    if ((rx & ~RX_FR) || g_cs.armed || (q->records & 31) == 0 || ring_half(ring)) {
        return NS_FULL;
    }
    switch (un_kind(op, pl)) {
    case NS_BIND:
    case NS_HOLD:
    case NS_SET:
        return NS_RUN;
    case NS_DRAW:
        return rs->pass.drop && !rs->render_off &&
                       rs->pass.gen == pass_gen_unshown() &&
                       !(g_nvn_gate.nkeep && keep_draw(rs))
                   ? NS_LEFT_OUT
                   : NS_FULL;
    default:
        return NS_FULL;
    }
}

/* All that comes before a record's own command. False: the record ends here.
   What every record pays is kept to a few loads and tests; the rest is out
   of line or behind one test. */
static inline __attribute__((always_inline)) bool rec_begin(NvnQueueHost *q, uint32_t op,
                                                            const void *pl, uint32_t size)
{
    NvnReplayState *rs = &q->rs;
    const QueueRing *ring = &g_rings[q - g_nvn.queues];
    const uint32_t rx = __atomic_load_n(&g_rx.bits, __ATOMIC_RELAXED);
    q->records++;
    if (rx & RX_FR) {
        fr_put(q, op, pl, size);
    }
    if (rs->unshown) {
        const uint32_t way = un_short(q, ring, rx, op, pl);
        if (way != NS_FULL) {
            g_rec_op = op;
            g_rec_index = q->records;
            g_pg_dropped += way == NS_LEFT_OUT;
            return way == NS_RUN;
        }
    }
    if (rx & RX_SLOW) {
        rec_extras(q, rx, op, pl, size);
    } else if ((rx & RX_DD_VB) && (op == OP_VBUF || op == OP_VSTREAM)) {
        dd_vb(q, op, pl);
    }
    g_rec_op = op;
    g_rec_index = q->records;
    if (__builtin_expect((q->records & 31) == 0 || ring_half(ring), 0)) {
        rec_between(q);
    }
    /* rs->rare is one word over the flags rec_gate looks at: with none set
       and no clear armed it would find nothing to do. */
    if (__builtin_expect(rs->rare != 0 || g_cs.armed || g_replay_rare_off, 0)) {
        g_un_full += rs->unshown;
        return rec_gate(q, rx, op, pl);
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
    if (g_o2n_fps.block) {
        o2n_fps_bind(&g_o2n_fps.state, n != 0, depth.w, depth.h);
    }
}

/* Render targets. */
static inline void op_targets(NvnQueueHost *q, const RecRenderTargets *r)
{
    NvnReplayState *rs = &q->rs;
    TargetViews v;
    rt_views(r, &v);
    const uint32_t n = v.n;
    const bool has_depth = v.has_depth;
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
    rt_bind(q->cb, rs, r, v.list, n, has_depth ? &v.depth : NULL);
    if (has_depth) {
        wlog_tex(q, W_DEPTH, r->depth.tex, &r->depth.view, NULL);
        depth_seen_note(q, r->depth.tex);
    }
    for (uint32_t i = 0; i < n; i++) {
        const RecTarget *t = &r->color[i];
        color_seen_note(q, t->tex, &t->view);
        wlog_tex(q, W_COLOR, t->tex, &t->view, NULL);
        static bool slice_told;
        const uint32_t slice = view_slice(t);
        if (slice && !slice_told) {
            slice_told = true; /* a note: o2nCmdBufSetColorTargetLayer binds the slice */
            O2N_INFO("NVN: the game draws into 3D texture %u, beginning with slice %u (the base "
                     "layer it gave)",
                     t->tex, slice);
        }
    }
    /* Kept to be bound again after a texture clear, with each slot's
       generation: 0 the depth target, then the colours. */
    rs->rt.last = *r;
    rs->rt.set = 1;
    memset(rs->rt.last_gen, 0, sizeof(rs->rt.last_gen));
    const NvnTexHost *h = nvn_tex_host(r->depth.tex);
    if (h) {
        rs->rt.last_gen[0] = h->gen;
    }
    for (uint32_t i = 0; i < 8 && i < r->ncolor; i++) {
        if ((h = nvn_tex_host(r->color[i].tex)) != NULL) {
            rs->rt.last_gen[i + 1] = h->gen;
        }
    }
    pass_targets(rs, r);
    if (g_clear_skip) {
        RecRenderTargets same; /* r as the clear skip compares it */
        cs_targets(r, &same);
        const bool was = g_cs.armed;
        o2n_cs_bind(&g_cs, &same, sizeof(same));
        g_cs_disarm[CS_WHY_BIND] += was && !g_cs.armed;
        g_cs_bound = true;
    }
    targets_sizes(r, n, has_depth);
    fp_bind(q, r, n, has_depth);
}

static inline void op_viewports(NvnQueueHost *q, const RecFloats *r)
{
    NvnReplayState *rs = &q->rs;
    _Static_assert(offsetof(DkViewport, near) == 4 * sizeof(float), "x, y, width, height first");
    const float *v = r->v;
    for (uint32_t i = r->first, end = r->first + r->n; i < end && i < 16; i++, v += 4) {
        memcpy(&rs->view.port[i], v, 4 * sizeof(float)); /* the depth range stays */
        rs->view.port_set |= (uint16_t)(1u << i);
        if (g_o2n_fps.block) {
            o2n_fps_viewport(&g_o2n_fps.state, v[0], v[1], v[2], v[3]);
        }
    }
    dkCmdBufSetViewports(q->cb, r->first, &rs->view.port[r->first], r->n);
    if (r->first != 0) {
        return;
    }
    const float w = rs->view.port[0].width, h = rs->view.port[0].height;
    if (r->n) {
        vp_seen((uint32_t)w, (uint32_t)h);
        pass_key_update(rs);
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

static inline __attribute__((always_inline)) void op_scissors(NvnQueueHost *q, const RecInts *r)
{
    NvnReplayState *rs = &q->rs;
    DkScissor s[16];
    const uint32_t n = r->n < 16 ? r->n : 16;
    const int32_t *v = r->v;
    for (uint32_t i = 0; i < n; i++, v += 4) {
        if (g_o2n_fps.block) {
            o2n_fps_scissor(&g_o2n_fps.state, v[0], v[1], v[2], v[3]);
        }
        uint32_t c[4];
        for (uint32_t k = 0; k < 4; k++) {
            c[k] = v[k] > 0 ? (uint32_t)v[k] : 0;
        }
        memcpy(&s[i], c, sizeof(c));
        if (r->first + i < 16) {
            rs->view.scissor[r->first + i] = s[i];
        }
    }
    if (rs->unshown &&
        o2n_held_scissors(&rs->held, r->first, (const uint32_t(*)[4])(const void *)s, n)) {
        g_held_recs++;
    } else {
        if (rs->unshown && rs->held.held) {
            held_send(q); /* past the 16 that can be held: in the game's order */
        }
        dkCmdBufSetScissors(q->cb, r->first, s, n);
    }
    if (!r->first && n) {
        g_cs_scissor = true;
        rs->view.scissor0_set = 1;
        rs->view.scissor0 = s[0];
    }
}

/* Target clears. values is what the clear skip compares: the kind first
   (cs_keeps knows 2 as the depth and stencil clear). */
static inline void op_clear_color(NvnQueueHost *q, const RecClearColor *r)
{
    const uint32_t mask = r->mask & 0xF;
    q->rs.rt.written = 1;
    fp_note(q, false);
    const uint32_t values[7] = {1,          r->index,   mask,      r->rgba[0],
                                r->rgba[1], r->rgba[2], r->rgba[3]};
    if (!cs_repeat(&q->rs, values, 7)) {
        dkCmdBufClearColor(q->cb, r->index, mask, r->rgba);
    }
}

static inline void op_clear_ds(NvnQueueHost *q, const RecClearDs *r)
{
    const bool depth = r->depth_mask != 0;
    const uint8_t stencil = (uint8_t)r->stencil, smask = (uint8_t)r->stencil_mask;
    q->rs.rt.written = 1;
    fp_note(q, false);
    uint32_t values[5] = {2, 0, depth, stencil, smask};
    memcpy(&values[1], &r->depth, sizeof(values[1]));
    if (!cs_repeat(&q->rs, values, 5)) {
        dkCmdBufClearDepthStencil(q->cb, depth, r->depth, smask, stencil);
    }
}

static inline void op_buffer(NvnReplayState *rs, uint32_t op, const RecBuffer *r)
{
    if (r->stage < NVN_STAGES && r->slot < 16) {
        uint64_t *e =
            (op == OP_UBO ? rs->bound.ubo : rs->bound.ssbo)[r->stage][r->slot];
        e[0] = r->addr;
        e[1] = r->size;
        stage_changed(rs, r->stage);
    }
}

static inline void op_push_const(NvnQueueHost *q, const RecPush *r)
{
    NvnReplayState *const rs = &q->rs;
    if (r->compute) {
        rs->dirty |= NVN_DIRTY_COMPUTE;
        memcpy(rs->own.push_cs + r->offset, r->data, r->size);
    } else if (rs->own.gpu) {
        dkCmdBufPushConstants(q->cb, rs->own.gpu + PUSH_GFX_BASE, O2N_PUSH_GROUP, r->offset,
                              r->size, r->data);
    }
}

/* Texture and image handles; each also is a row of the driver's bank 2. */
static inline void op_handle(NvnReplayState *rs, uint32_t op, const RecHandle *r)
{
    const uint32_t st = r->stage, s = r->slot;
    if (st >= NVN_STAGES) {
        return;
    }
    uint32_t row;
    switch (op) {
    case OP_TEXTURE:
        if (s >= 32) {
            stage_changed(rs, st);
            return;
        }
        rs->bound.tex[st][s] = r->handle;
        row = O2N_PACK_C2_TEX;
        break;
    case OP_IMAGE:
        if (s >= 8) {
            stage_changed(rs, st);
            return;
        }
        rs->bound.img[st][s] = r->handle;
        row = O2N_PACK_C2_IMG;
        break;
    default: /* separate textures and samplers */
        if (s >= O2N_PACK_C2_SEP_SLOTS) {
            return;
        }
        if (op == OP_SEP_TEXTURE) {
            rs->bound.sep_tex[st][s] = (uint32_t)r->handle;
            row = O2N_PACK_C2_SEPTEX;
        } else {
            rs->bound.sep_samp[st][s] = (uint32_t)r->handle;
            row = O2N_PACK_C2_SEPSAMP;
        }
        break;
    }
    c2_touch(rs, st, row + 8 * s);
    stage_changed(rs, st);
}

static inline void op_vbuf(NvnQueueHost *q, const RecBuffer *r)
{
    NvnReplayState *const rs = &q->rs;
    const uint32_t slot = r->slot, size = (uint32_t)r->size;
    if (slot >= 16) {
        return;
    }
    note_uncached_buf(r->addr, 1, "vertex");
    if (rs->unshown) {
        o2n_held_vbuf(&rs->held, slot, r->addr, size);
        g_held_recs++;
    } else {
        vbuf_send(q->cb, slot, r->addr, size);
        rs->vtx.addr[slot] = r->addr;
        rs->vtx.ok &= r->addr != 0;
    }
}

/* Stream strides and divisors, two words each: like the attributes, deko3d
   writes all 16 at a bind. */
static inline void op_vstream(NvnQueueHost *q, const RecWords *r)
{
    NvnReplayState *rs = &q->rs;
    const uint32_t n = r->n < 16 ? r->n : 16, bytes = n * 8;
    const bool same = rs->vtx.nstream_sent == n && !memcmp(rs->vtx.stream_sent, r->words, bytes);
    if (same) {
        g_vs_repeats++;
        return;
    }
    rs->vtx.nstream_sent = (uint8_t)n;
    memcpy(rs->vtx.stream_sent, r->words, bytes);
    g_vs_sent++;
    dkCmdBufBindVtxBufferState(q->cb, (const DkVtxBufferState *)r->words, n);
}

static inline void op_blend(NvnQueueHost *q, const RecWords *r)
{
    const uint32_t target = r->words[0] & 7;
    if (q->rs.unshown) {
        o2n_held_blend(&q->rs.held, target, r->words[1]);
        g_held_recs++;
        return;
    }
    DkBlendState b;
    memcpy(&b, &r->words[1], sizeof(b));
    bind_blend(q->cb, target, &b);
}

static inline void op_chmask(NvnQueueHost *q, const RecWords *r)
{
    if (q->rs.unshown) {
        o2n_held_chmask(&q->rs.held, r->words[0]);
        g_held_recs++;
        return;
    }
    const DkColorWriteState w = {r->words[0]};
    dkCmdBufBindColorWriteState(q->cb, &w);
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

static __attribute__((noinline)) void op_multisample(NvnQueueHost *q, const RecWords *r)
{
    NvnMultisampleState m;
    memcpy(&m, r->words, sizeof(m));
    DkMultisampleState d; /* what NVN has no setting for keeps deko3d's default */
    dkMultisampleStateDefaults(&d);
    d.mode = ms_mode(m.samples, DkMsMode_1x);
    /* NVN SetRasterSamples: more coverage samples than the target has colour
       samples; 0 is the target's own count. */
    if (m.raster_samples > 8) {
        ONCE("NVN: the game wants %u raster samples, more than the 8 of deko3d", m.raster_samples);
    }
    d.rasterizerMode = m.enable ? ms_mode(m.raster_samples, d.mode) : DkMsMode_1x;
    d.coverageModulation = (DkCoverageModulation)(m.coverage_modulation & 3);
    d.coverageToColorOutput = m.coverage_to_color & 7;
    d.coverageToColorEnable = (m.coverage_to_color & NVN_MS_COV2COLOR_ON) != 0;
    d.alphaToCoverageDither = m.a2c_dither;
    d.alphaToCoverageEnable = m.alpha_to_coverage;
    dkCmdBufBindMultisampleState(q->cb, &d);
}
