/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* The records a frame has few of, or none: a function of its own, so that the
   loop over all others stays small. */
static __attribute__((noinline)) void replay_seldom(NvnQueueHost *q, uint32_t op, const void *pl)
{
    switch (op) {
    case OP_EVENT:
        op_event(q, pl);
        break;
    case OP_COUNTER:
        op_counter(q, pl);
        break;
    case OP_REPORT_VALUE:
        op_report_value(q, pl);
        break;

    case OP_MULTI_DRAW_COUNT:
        q->rs.rt.written = 1; /* even if an error ends the draws */
        op_multi_draw(q, pl);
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

/* One record. Inlined into the walk's loop (list_walk), so its prologue is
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
    if (!rec_begin(q, (CapRec){pl, op, size})) {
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
        fp_barrier(q, w->words[0]);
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
   then come from the CPU's cache (o2n_nvn_cmd_walk_inline). Where the
   command memory is cached that copy is only extra work. Which way wins
   depends on the scene, so the replay measures: a trial plays each pair of
   frames once each way, then the faster way holds. Service thread only. */
enum {
    READ_TRIAL = 128, /* frames of a trial: 64 pairs */
    READ_HOLD = 2048, /* frames its answer holds, about half a minute at 60 a second */
    READ_LOOK = 64,   /* frames of a hold between two looks at the scene */
    READ_FEW = 500,   /* records a frame; below that the answer does not matter */
    READ_WINDOW = 8192, /* bytes copied at a time; they stay in the L1 cache */
};
_Static_assert(READ_WINDOW % 8 == 0, "a list walks through this window in words of 8 bytes");
enum { READ_IN_PLACE, READ_COPIED };

static struct {
    uint8_t way;    /* of this submit */
    uint8_t best;   /* the last trial's winner */
    bool holds;     /* no trial runs */
    uint32_t left;  /* frames the trial or the hold still takes, never 0 between submits */
    uint32_t frame; /* g_shown_gen at the last submit */
    struct {
        uint64_t ticks, records;
    } trial[2]; /* what the running one has measured, by way */
    uint64_t usual; /* the last trial's records in READ_LOOK frames; 0: no answer yet */
    struct {
        uint32_t frames;
        uint64_t records;
    } since; /* the hold's last look */
    uint32_t trials, copied_won, cut_short; /* for the log */
} g_read = {.best = READ_COPIED, .left = READ_TRIAL};
static _Alignas(64) uint8_t g_read_window[READ_WINDOW]; /* the copied stretch */
static bool g_replaying;

/* 19.2 MHz ticks for n records as ns a record. */
static unsigned long read_ns(uint64_t ticks, uint64_t n)
{
    return (unsigned long)(ticks * 625 / 12 / n);
}

/* The trial's last frame is over: the hold begins. */
static void read_trial_end(void)
{
    const uint64_t rc = g_read.trial[READ_COPIED].records, tc = g_read.trial[READ_COPIED].ticks;
    const uint64_t rp = g_read.trial[READ_IN_PLACE].records;
    const uint64_t tp = g_read.trial[READ_IN_PLACE].ticks;
    memset(g_read.trial, 0, sizeof(g_read.trial));
    memset(&g_read.since, 0, sizeof(g_read.since));
    g_read.holds = true;
    if (!rc || !rp) { /* one way had no submits: the next trial comes soon */
        g_read.left = READ_TRIAL;
        return;
    }
    const bool copied = tc * rp <= tp * rc;
    g_read.best = copied ? READ_COPIED : READ_IN_PLACE;
    g_read.left = READ_HOLD;
    g_read.usual = (rc + rp) * READ_LOOK / READ_TRIAL;
    g_read.copied_won += copied;
    const uint32_t nth = ++g_read.trials;
    if (nth <= 4 || nth % 16 == 0) {
        O2N_INFO_LONG("NVN: replay reads, trial %u (%u frames each way, %lu records a frame): "
                      "%lu ns a record if copied first, %lu ns in place. For up to %u frames: "
                      "%s (%u of %u trials were for copying first; %u holds ended early, as "
                      "the records a frame changed)",
                      nth, READ_TRIAL / 2, LU((rc + rp) / READ_TRIAL), read_ns(tc, rc),
                      read_ns(tp, rp), READ_HOLD, copied ? "copied first" : "in place",
                      g_read.copied_won, nth, g_read.cut_short);
    }
}

/* One more frame of a hold: true when the records a frame have more than
   doubled or halved since the trial, so that its answer may be another. */
static bool read_scene_changed(void)
{
    if (++g_read.since.frames != READ_LOOK) {
        return false;
    }
    const uint64_t now = g_read.since.records, then = g_read.usual;
    memset(&g_read.since, 0, sizeof(g_read.since));
    const uint64_t most = now > then ? now : then;
    const uint64_t least = now > then ? then : now;
    if (!then || most < READ_LOOK * READ_FEW || most <= 2 * least) {
        return false;
    }
    g_read.cut_short++;
    return true;
}

/* The way of this frame in a trial. The order in a pair of frames is picked by
   a hash of its number, so work a game does every other frame favours neither
   way: a 32-bit mixer (lowbias32), its top bit. */
static uint8_t read_trial_way(uint32_t frame)
{
    uint32_t h = frame >> 1;
    h = (h ^ h >> 16) * 0x7feb352du;
    h = (h ^ h >> 15) * 0x846ca68bu;
    return (uint8_t)((frame & 1) ^ h >> 31);
}

/* A submit begins: the way its lists are read. All submits of a frame are
   read the same way. */
static void read_begin(void)
{
    if (g_read.frame != g_shown_gen) {
        g_read.frame = g_shown_gen;
        const bool over = --g_read.left == 0;
        if (!g_read.holds) {
            if (over) {
                read_trial_end();
            }
        } else if (over || read_scene_changed()) {
            g_read.holds = false;
            g_read.left = READ_TRIAL;
        }
    }
    g_read.way = g_read.holds ? g_read.best : read_trial_way(g_read.frame);
}

/* A submit's replay took this long for this many records. */
static void read_end(uint64_t ticks, uint64_t records)
{
    if (g_read.holds) {
        g_read.since.records += records;
        return;
    }
    g_read.trial[g_read.way].ticks += ticks;
    g_read.trial[g_read.way].records += records;
}

/* The queue's render condition, if it has one now: set for a list, or ended. */
static inline void list_condition(NvnQueueHost *q, bool on)
{
    if (q->rs.cond.mode) {
        o2nCmdBufSetRenderCondition(q->cb, on ? q->rs.cond.addr : 0, on ? q->rs.cond.mode : 1);
    }
}

/* Replays command list `handle` of the game on q; out of line, as it holds
   the loop over the records. Its render condition ends with it: what the
   runtime itself draws on the queue between lists (presenting) always draws. */
static __attribute__((noinline)) O2nNvnWalk list_walk(NvnQueueHost *q, uint64_t handle)
{
    O2nNvnWalk walk = {.bad = 3, .bad_at = handle};
    list_condition(q, true);
    if (g_replaying) {
        /* Cannot happen: lists are replayed by submits alone, no record
           starts one, and a split serves only calls that replay nothing. A
           walk that allowed it would hold every record handler twice. */
        ONCE("NVN: queue %u: a list calls one from inside a replay, which is not followed",
             queue_index(q) + 1);
    } else {
        g_replaying = true; /* an error in here ends the submit: service_guard_hit */
        const O2nNvnReadWindow win = {g_read.way == READ_COPIED ? g_read_window : NULL,
                                      READ_WINDOW, &g_rec_delta};
        o2n_nvn_cmd_walk_inline(handle, replay_rec, q, &win, &walk);
        g_replaying = false;
    }
    list_condition(q, false);
    return walk;
}

/* From the reports below: GPU timestamps. */
static void ds_submit(NvnQueueHost *q, bool begins);
static bool fp_mark(NvnQueueHost *q, uint32_t kind, uint8_t from);

/* What this submit's records are replayed with: nothing is taken as known of
   the state sent before it. */
static void submit_begin(NvnQueueHost *q, uint32_t flags)
{
    NvnReplayState *rs = &q->rs;
    rs->unshown = (flags & NVN_SUBMIT_UNSHOWN) != 0;
    rs->pgate = nvn_pgate_on();
    g_pg.unshown_submits += rs->unshown;
    o2n_nvn_nocpu_sweep();
    /* These two settings count as they are now for the whole submit. */
    const bool info = o2n_log_get_level() >= O2N_LOG_INFO;
    o2n_nvn_rx_put(RX_FR | RX_DIAG,
                   (info ? RX_FR : 0) | (g_o2n_gfx.diagnostics ? RX_DIAG : 0));
    ring_begin(q);
    rs->vtx.nattr_sent = NVN_VTX_UNSENT;
    rs->vtx.nstream_sent = NVN_VTX_UNSENT;
    rs->own.support_sent = 0;
    cs_submit_edge(); /* a clear of the submit before does not count here */
}

/* Replays command list `handle` on q. */
static void submit_list(NvnQueueHost *q, uint64_t handle)
{
    const O2nNvnWalk w = list_walk(q, handle);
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

/* A submit's lists are replayed, in `ticks`: its sums, what must be in the
   last list, and that one goes to the GPU. */
static void submit_end(NvnQueueHost *q, SubmitSplit *split, uint64_t ticks, uint64_t records)
{
    const bool unshown = q->rs.unshown != 0;
    split->on = false;
    read_end(ticks, records);
    ReplaySum *const sum = &g_rp[unshown];
    sum->n++;
    sum->ticks += ticks;
    sum->recs += records;
    if (split->timed) {
        (void)fp_mark(q, O2N_PT_SUBMIT_END, O2N_PT_FROM_SUBMIT);
    }
    ds_submit(q, false);
    cs_submit_edge(); /* no clear stays armed for the next */
    q->rs.unshown = 0; /* the submit's marks still say what it was */
    ring_submit(q);
}

/* A game submit: its n command lists as deko3d commands on the queue, handed
   to the GPU in one list or several (list_early). */
static uint32_t submit(uint32_t slot, uint32_t n, const uint64_t *handles, uint32_t flags)
{
    NvnQueueHost *const q = &g_nvn.queues[slot - 1];
    if (!q->q) {
        return k_fail;
    }
    submit_begin(q, flags);
    const bool timed = fp_mark(q, O2N_PT_SUBMIT_START, O2N_PT_FROM_SUBMIT);
    ds_submit(q, true);
    read_begin();
    const uint64_t before = q->records, start = armGetSystemTick();
    SubmitSplit *const split = &g_split[slot - 1];
    *split = (SubmitSplit){.t0 = start, .on = !g_replay_off.split, .timed = timed};
    for (const uint64_t *h = handles, *const end = handles + n; h < end; h++) {
        submit_list(q, *h);
    }
    if (q->rs.held.waiting) { /* the next submit may be of a shown frame */
        held_send(q);
    }
    submit_end(q, split, armGetSystemTick() - start, q->records - before);
    const uint64_t nth = q->submits;
    if (nth == 3 || !(nth & (nth - 1))) {
        O2N_INFO("NVN: queue %u has had %lu submit(s): %lu draws in %lu records, %lu more left out "
                 "as they have no shader; deko3d errors: %u",
                 slot, LU(nth), LU(q->draws), LU(q->records), LU(q->skipped_draws), g_dk_errors);
    }
    return 0;
}
