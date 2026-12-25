/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* The records a frame has few of, or none: a function of its own, so that the
   loop over all others stays small. */
static __attribute__((noinline)) void replay_seldom(NvnQueueHost *q, uint32_t op, const void *pl)
{
    switch (op) {
    case OP_EVENT:
        event_op(q, pl);
        break;
    case OP_COUNTER:
        op_counter(q, pl);
        break;
    case OP_REPORT_VALUE:
        op_report_value(q, pl);
        break;

    case OP_MULTI_DRAW_COUNT:
        q->rs.rt.written = 1; /* even if an error ends the draws */
        multi_draw_count(q, pl);
        break;
    case OP_DRAW_INDIRECT:
        op_draw_indirect(q, false, pl);
        break;
    case OP_DRAW_IDX_INDIRECT:
        op_draw_indirect(q, true, pl);
        break;
    case OP_DISPATCH_INDIRECT:
        op_dispatch_indirect(q, pl);
        break;

    case OP_RESOLVE:
        op_resolve(q, pl);
        break;
    case OP_COPY_B2T:
        op_copy_b2t(q, pl);
        break;
    case OP_COPY_T2B:
        op_copy_t2b(q, pl);
        break;
    case OP_COPY_T2T:
        op_copy_t2t(q, pl);
        break;
    case OP_CLEAR_TEX:
        clear_texture(q, pl);
        break;
    case OP_CLEAR_BUF: {
        const RecClearBuf *const r = pl;
        buffer_fill(q, r->dst, r->size, r->value);
        break;
    }

    case OP_MULTISAMPLE:
        op_multisample(q, pl);
        break;
    case OP_DEPTH_BOUNDS:
        op_depth_bounds(q, pl);
        break;

    case OP_UNSUPPORTED:
        op_unsupported(pl);
        break;
    default:
        ONCE("NVN: record %u in a command buffer is none the runtime writes", op);
        break;
    }
}

/* One record. Inlined into the walk's loop (replay_list), so its prologue is
   paid once a list. What runs often is inlined here in turn, the rest is out
   of line and keeps the loop and its frame small. */
static inline __attribute__((always_inline)) void replay_rec(void *ctx, uint32_t op,
                                                             const void *pl, uint32_t size)
{
    NvnQueueHost *const q = ctx;
    if (__builtin_expect(op == OP_DEFER, 0)) {
        /* What the game bound was only known at the submit: the record as it
           is without that stands behind a head. */
        const RecDefer *const head = pl;
        pl = head + 1;
        op = head->op;
        size -= (uint32_t)sizeof(*head);
    }
    if (!rec_begin(q, op, pl, size)) {
        return;
    }
    NvnReplayState *const rs = &q->rs;
    const RecWords *const w = pl; /* for those that are a list of words */
    switch (op) {
    case OP_DRAW:
    case OP_DRAW_IDX:
        op_draw(q, op, pl);
        break;
    case OP_DISPATCH:
        op_dispatch(q, pl);
        break;

    /* What the next draw or dispatch sends. */
    case OP_PROGRAM:
        bind_program(q, pl);
        break;
    case OP_UBO:
    case OP_SSBO:
        op_buffer(rs, op, pl);
        break;
    case OP_TEXTURE:
    case OP_SEP_TEXTURE:
    case OP_SEP_SAMPLER:
    case OP_IMAGE:
        op_handle(rs, op, pl);
        break;
    case OP_TEX_POOL:
    case OP_SAMP_POOL:
        op_pool(q, op, pl);
        break;
    case OP_PUSH_CONST:
        op_push_const(q, pl);
        break;
    case OP_UPDATE_UBO:
        op_update_ubo(q, pl);
        break;

    /* Vertices. */
    case OP_VBUF:
        op_vbuf(q, pl);
        break;
    case OP_VATTRIB:
        op_vattrib(q, w);
        break;
    case OP_VSTREAM:
        op_vstream(q, w);
        break;
    case OP_PATCH_SIZE:
        op_patch_size(q, w);
        break;
    case OP_PRIM_RESTART:
        dkCmdBufSetPrimitiveRestart(q->cb, w->words[0] != 0, w->words[1]);
        break;

    /* From the rasterizer on. */
    case OP_VIEWPORTS:
        op_viewports(q, pl);
        break;
    case OP_SCISSORS:
        op_scissors(q, pl);
        break;
    case OP_DEPTH_RANGES:
        op_depth_ranges(q, pl);
        break;
    case OP_POLYGON:
        op_polygon(q, w);
        break;
    case OP_POLY_OFFSET:
        op_poly_offset(q, w);
        break;
    case OP_RAST_DISCARD:
        rs->rast.discard = w->words[0] != 0;
        rast_bind(q->cb, rs);
        break;
    case OP_DEPTH_STENCIL:
        op_depth_stencil(q, w);
        break;
    case OP_STENCIL:
        op_stencil(q, w);
        break;
    case OP_BLEND:
        op_blend(q, w);
        break;
    case OP_COLOR:
        op_color(q->cb, w);
        break;
    case OP_CHMASK:
        op_chmask(q, w);
        break;
    case OP_STATE:
        state_op(q, w);
        break;

    /* Passes, and what lies between them. */
    case OP_RENDER_TARGETS:
        op_targets(q, pl);
        break;
    case OP_CLEAR_COLOR:
        op_clear_color(q, pl);
        break;
    case OP_CLEAR_DS:
        op_clear_ds(q, pl);
        break;
    case OP_COPY_BUF:
        op_copy_buf(q, pl);
        break;
    case OP_BARRIER:
        barrier(q, w->words[0]);
        fp_count(q, true, w->words[0]);
        break;
    case OP_FENCE:
        op_fence(q, w);
        break;
    case OP_WAIT:
        op_wait(q, w);
        break;

    default:
        replay_seldom(q, op, pl);
        break;
    }
}

/* How the walk reads the records. Much of a game's command memory is
   uncached for the CPU (its pools also hold GPU data and are GPU memory
   blocks), so every load of a record goes to memory, and the next record
   cannot be found before this one's size is in. Copying a stretch first
   replaces those by loads that need not wait for each other, and the records
   then come from the CPU's cache (o2n_nvn_cmd_walk_win_inline). Where the
   command memory is cached that copy is only extra work. Which way wins
   depends on the scene, so the replay measures. A trial of RW_TRIAL frames
   plays each pair of frames once each way, the order in a pair picked by a
   hash of its number (work a game does every other frame then favours
   neither way). The faster way holds for RW_HOLD frames, or until the
   records of RW_WATCH frames have more than doubled or halved against the
   trial's: another scene. Service thread only. */
#define REPLAY_WIN 8192u /* bytes copied at a time */
/* In frames: */
#define RW_WATCH 64u
#define RW_TRIAL 128u
#define RW_HOLD 2048u
#define RW_WATCH_MIN 500u /* records a frame; with fewer both times no new trial */
_Static_assert(REPLAY_WIN % 8 == 0, "a list walks through this window in words of 8 bytes");
static uint8_t g_replay_win[REPLAY_WIN] __attribute__((aligned(64)));
static bool g_replaying;
enum { RW_IN_PLACE, RW_COPIED };
static struct {
    struct {
        uint64_t ticks, recs;
    } way[2];               /* the running trial, by way */
    uint8_t now, best;      /* this submit's way; the last trial's winner */
    uint32_t frame;         /* g_shown_gen at the last submit */
    uint32_t trial;         /* frames the trial still takes, 0 in a hold */
    uint32_t hold;          /* frames the hold still takes */
    uint32_t trials, copied_won, ended_early;
    uint64_t trial_recs;    /* the last trial's records per RW_WATCH frames; 0: no trial yet */
    uint64_t watch_recs;    /* the hold's records since they were last compared, */
    uint32_t watch_frames;  /* and frames */
} g_rw = {.best = RW_COPIED, .trial = RW_TRIAL};

/* 19.2 MHz ticks for n records as ns a record. */
static unsigned long rw_ns(uint64_t ticks, uint64_t n)
{
    return (unsigned long)(ticks * 625 / 12 / n);
}

/* The trial's last frame is over. */
static void rw_trial_end(void)
{
    const uint64_t rc = g_rw.way[RW_COPIED].recs, tc = g_rw.way[RW_COPIED].ticks;
    const uint64_t rp = g_rw.way[RW_IN_PLACE].recs, tp = g_rw.way[RW_IN_PLACE].ticks;
    g_rw.hold = RW_TRIAL; /* one way had no submits: the next trial comes soon */
    if (rc && rp) {
        const bool copied = tc * rp <= tp * rc;
        g_rw.best = copied ? RW_COPIED : RW_IN_PLACE;
        g_rw.hold = RW_HOLD;
        g_rw.trials++;
        g_rw.copied_won += copied;
        g_rw.trial_recs = (rc + rp) * RW_WATCH / RW_TRIAL;
        if (g_rw.trials <= 4 || g_rw.trials % 16 == 0) {
            O2N_INFO_LONG("NVN: replay reads, trial %u (%u frames each way, %lu records a frame): "
                          "%lu ns a record if copied first, %lu ns in place. For up to %u frames: "
                          "%s (%u of %u trials were for copying first; %u holds ended early, as "
                          "the records a frame changed)",
                          g_rw.trials, RW_TRIAL / 2, LU((rc + rp) / RW_TRIAL), rw_ns(tc, rc),
                          rw_ns(tp, rp), RW_HOLD, copied ? "copied first" : "in place",
                          g_rw.copied_won, g_rw.trials, g_rw.ended_early);
        }
    }
    memset(g_rw.way, 0, sizeof(g_rw.way));
    g_rw.watch_recs = 0;
    g_rw.watch_frames = 0;
}

/* One more frame of a hold: true when the scene has changed so much since
   the trial that its answer may be another. */
static bool rw_scene_changed(void)
{
    if (++g_rw.watch_frames < RW_WATCH) {
        return false;
    }
    const uint64_t now = g_rw.watch_recs, then = g_rw.trial_recs;
    g_rw.watch_recs = 0;
    g_rw.watch_frames = 0;
    const uint64_t most = now > then ? now : then;
    if (!then || most < (uint64_t)RW_WATCH * RW_WATCH_MIN ||
        (now <= 2 * then && then <= 2 * now)) {
        return false;
    }
    g_rw.ended_early++;
    return true;
}

/* A submit begins: the way its lists are read. */
static void rw_begin(void)
{
    if (g_rw.frame != g_shown_gen) {
        g_rw.frame = g_shown_gen;
        if (g_rw.trial) {
            if (--g_rw.trial == 0) {
                rw_trial_end();
            }
        } else {
            if (g_rw.hold) {
                g_rw.hold--;
            }
            if (!g_rw.hold || rw_scene_changed()) {
                g_rw.trial = RW_TRIAL;
            }
        }
    }
    if (!g_rw.trial) {
        g_rw.now = g_rw.best;
        return;
    }
    /* The pair's number through a 32-bit mixer (lowbias32), its top bit. */
    uint32_t h = g_rw.frame >> 1;
    h = (h ^ h >> 16) * 0x7feb352du;
    h = (h ^ h >> 15) * 0x846ca68bu;
    g_rw.now = (uint8_t)((g_rw.frame & 1) ^ h >> 31);
}

/* A submit's replay took this long for this many records. */
static void rw_end(uint64_t ticks, uint64_t recs)
{
    if (g_rw.trial) {
        g_rw.way[g_rw.now].ticks += ticks;
        g_rw.way[g_rw.now].recs += recs;
    } else {
        g_rw.watch_recs += recs;
    }
}

/* The queue's render condition, if it has one now: set for a list, or ended. */
static inline void list_condition(NvnQueueHost *q, bool on)
{
    if (q->rs.cond.mode) {
        o2nCmdBufSetRenderCondition(q->cb, on ? q->rs.cond.addr : 0, on ? q->rs.cond.mode : 1);
    }
}

/* Replays one command list of the game. Its render condition ends with it:
   what the runtime itself draws on the queue between lists (presenting)
   always draws. */
static __attribute__((noinline)) void replay_list(NvnQueueHost *q, uint64_t handle,
                                                  O2nNvnWalk *w)
{
    list_condition(q, true);
    if (!g_replaying) {
        g_replaying = true;
        o2n_nvn_cmd_walk_win_inline(handle, replay_rec, q,
                                    g_rw.now == RW_COPIED ? g_replay_win : NULL, REPLAY_WIN,
                                    &g_rec_delta, w);
        g_replaying = false;
    } else {
        /* Cannot happen: lists are replayed by submits alone, no record
           starts one, and a split serves only calls that replay nothing. A
           walk that allowed it would hold every record handler twice. */
        ONCE("NVN: queue %u: a list calls one from inside a replay, which is not followed",
             (unsigned)(q - g_nvn.queues) + 1);
        *w = (O2nNvnWalk){.bad = 3, .bad_at = handle};
    }
    list_condition(q, false);
}

/* From the reports below: GPU timestamps and the present. */
static void fp_present(uint32_t qslot);
enum { DS_START, DS_MID, DS_END }; /* a mark for draw_timing: where in a submit */
static void ds_mark(NvnQueueHost *q, uint16_t ent, int kind);
static bool fp_mark(NvnQueueHost *q, uint32_t kind);
/* For the present being run: the present gate group it ends (taken by nvn.c
   nvnQueuePresentTexture when the game presents), or the refreshes a frame of
   several steps is held for (frame_steps). */
static uint32_t g_present_group, g_present_steps;

/* What this submit's records are replayed with: nothing is taken as known of
   the state sent before it. */
static void submit_begin(NvnQueueHost *q, uint32_t flags)
{
    NvnReplayState *rs = &q->rs;
    rs->unshown = (flags & NVN_SUBMIT_UNSHOWN) != 0;
    rs->pgate = nvn_pgate_on();
    g_pg_unshown += rs->unshown;
    o2n_nvn_nocpu_sweep();
    /* These two settings count as they are now for the whole submit. */
    const bool info = o2n_log_get_level() >= O2N_LOG_INFO;
    o2n_nvn_rx_put(RX_FR | RX_DIAG,
                   (info ? RX_FR : 0) | (g_o2n_gfx.diagnostics ? RX_DIAG : 0));
    ring_begin(q);
    rs->vtx.nattr_sent = NVN_VTX_UNSENT;
    rs->vtx.nstream_sent = NVN_VTX_UNSENT;
    rs->own.support_sent = 0;
    cs_submit_edge();
}

/* Replays command list `handle` on q. */
static void submit_list(NvnQueueHost *q, uint64_t handle)
{
    O2nNvnWalk w;
    replay_list(q, handle, &w);
    if (!w.bad) {
        return;
    }
    /* 1: neither a piece nor a link, but a control word that the walk could
       read; it is printed. */
    const uint64_t word = w.bad == 1 ? *(const uint64_t *)(uintptr_t)w.bad_at : 0;
    O2N_ERR("NVN: a broken list (%d) in command buffer 0x%lx, after %u records: at 0x%lx, word "
            "0x%lx",
            w.bad, LU(handle), w.records, LU(w.bad_at), LU(word));
}

/* A game submit: its n command lists as deko3d commands on the queue, handed
   to the GPU in one list or several (list_split). */
static uint32_t submit(uint32_t slot, uint32_t n, const uint64_t *handles, uint32_t flags)
{
    NvnQueueHost *const q = &g_nvn.queues[slot - 1];
    if (!q->q) {
        return k_fail;
    }
    submit_begin(q, flags);
    const bool timed = fp_mark(q, O2N_PT_SUBMIT_START);
    ds_mark(q, O2N_DT_NONE, DS_START);
    rw_begin();
    const uint64_t before = q->records, start = armGetSystemTick();
    SubmitSplit *const split = &g_split[slot - 1];
    split->t0 = start;
    split->n = 0;
    split->on = !g_split_off;
    split->timed = timed;
    for (const uint64_t *h = handles, *const end = handles + n; h < end; h++) {
        submit_list(q, *h);
    }
    if (q->rs.held.held) {
        held_send(q);
    }
    split->on = false;
    const uint64_t ticks = armGetSystemTick() - start, records = q->records - before;
    rw_end(ticks, records);
    ReplaySum *const sum = &g_rp[q->rs.unshown != 0];
    sum->n++;
    sum->ticks += ticks;
    sum->recs += records;
    if (split->timed) {
        (void)fp_mark(q, O2N_PT_SUBMIT_END);
    }
    ds_mark(q, O2N_DT_NONE, DS_END);
    cs_submit_edge();
    q->rs.unshown = 0; /* the submit's marks still say what it was */
    ring_submit(q);
    const uint64_t nth = q->submits;
    if (nth == 3 || !(nth & (nth - 1))) {
        O2N_INFO("NVN: queue %u has had %lu submit(s): %lu draws in %lu records, %lu more left out "
                 "as they have no shader; deko3d errors: %u",
                 slot, LU(nth), LU(q->draws), LU(q->records), LU(q->skipped_draws), g_dk_errors);
    }
    return 0;
}
