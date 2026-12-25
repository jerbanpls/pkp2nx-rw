/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* --- clears that repeat (gpu_clear_skip: o2n/config.h, o2n/clearskip.h) ------
 *
 * A clear equal to the armed one is not sent. One tracker does for every
 * queue: the service thread replays submits one after the other, and
 * nothing is armed where one starts or ends. A submit's clears count only
 * once it has bound targets and set scissor 0 itself; before that the GPU's
 * state may differ from the replay's. */

/* What disarms a clear besides the records of other kinds. */
enum { CS_BY_BIND, CS_BY_CLEAR, CS_BY_SUBMIT, CS_BY_NOBIND, CS_REASONS };
static const char *const k_cs_reason[CS_REASONS] = {
    [CS_BY_BIND] = "a bind of other targets",
    [CS_BY_CLEAR] = "a clear that differs",
    [CS_BY_SUBMIT] = "a submit's start or end",
    [CS_BY_NOBIND] = "a clear whose submit set neither targets nor scissor 0",
};

static struct {
    AltOption option;
    O2nClearSkip last; /* the armed clear, if it is */
    bool of_depth; /* the armed one clears depth and stencil */
    /* What this submit has done itself so far. */
    bool bound, scissor;
    /* Since the last frame pacing summary: clears not sent, and what disarmed
       one, first by the record's OP_*, then by CS_BY_*. */
    uint64_t skipped;
    uint32_t disarmed[OP_COUNT + CS_REASONS];
} g_cs = {.option.on = true};
_Static_assert(sizeof(RecRenderTargets) <= O2N_CS_TARGETS_MAX, "clear skip targets");

/* Nothing is armed any more, for a reason that is not counted. */
static inline void cs_drop(void)
{
    o2n_cs_reset(&g_cs.last);
}

void o2n_nvn_set_clear_skip(uint32_t mode)
{
    g_cs.option = alt_option(mode, O2N_CLEAR_SKIP_OFF);
    cs_drop();
}

static void cs_disarm(uint32_t by)
{
    g_cs.disarmed[OP_COUNT + by] += g_cs.last.armed;
    cs_drop();
}

/* The records an armed clear survives. They write no memory and set nothing
   a clear looks at: it ignores blending, the depth and stencil tests, the
   polygon state and the viewport, and scissor 0 is compared when the next
   clear comes. Target binds and clears are here because their own replay
   judges them. The logic op and the channel mask matter to colour clears
   only. Not here, among others: rasterizer discard, multisample and the
   small dynamic state. */
enum { CS_ENDS, CS_LIVES, CS_DEPTH_LIVES };
static const uint8_t k_cs_after[OP_COUNT] = {
    [OP_RENDER_TARGETS] = CS_LIVES, [OP_CLEAR_COLOR] = CS_LIVES,
    [OP_CLEAR_DS] = CS_LIVES,       [OP_VIEWPORTS] = CS_LIVES,
    [OP_DEPTH_RANGES] = CS_LIVES,   [OP_SCISSORS] = CS_LIVES,
    [OP_BLEND] = CS_LIVES,          [OP_DEPTH_STENCIL] = CS_LIVES,
    [OP_DEPTH_BOUNDS] = CS_LIVES,   [OP_POLYGON] = CS_LIVES,
    [OP_POLY_OFFSET] = CS_LIVES,    [OP_PRIM_RESTART] = CS_LIVES,
    [OP_PATCH_SIZE] = CS_LIVES,     [OP_BARRIER] = CS_LIVES,
    [OP_COLOR] = CS_DEPTH_LIVES,    [OP_CHMASK] = CS_DEPTH_LIVES,
};

/* A record is about to be replayed: does it end the armed clear? */
static inline void cs_record(uint32_t op)
{
    if (!g_cs.last.armed) {
        return;
    }
    const uint32_t after = op < OP_COUNT ? k_cs_after[op] : CS_ENDS;
    if (after == CS_LIVES || (after == CS_DEPTH_LIVES && g_cs.of_depth)) {
        return;
    }
    if (op < OP_COUNT) {
        g_cs.disarmed[op]++;
    }
    cs_drop();
}

/* A submit starts or ends. */
static void cs_submit_edge(void)
{
    cs_disarm(CS_BY_SUBMIT);
    g_cs.bound = g_cs.scissor = false;
}

/* A target with nothing but what it is: the tracker compares bytes. */
static inline RecTarget cs_target(const RecTarget *t)
{
    _Static_assert(sizeof(RecTarget) == 8 + sizeof(NvnView) && sizeof(NvnView) == 16,
                   "no padding, which would hold chance bytes");
    return (RecTarget){.tex = t->tex, .view = t->view};
}

/* The targets of r that are in use; all else is 0. */
static RecRenderTargets cs_targets(const RecRenderTargets *r)
{
    _Static_assert(sizeof(RecRenderTargets) == 8 + 9 * sizeof(RecTarget), "no padding here either");
    RecRenderTargets used = {.depth = cs_target(&r->depth)};
    while (used.ncolor < 8 && used.ncolor < r->ncolor) {
        used.color[used.ncolor] = cs_target(&r->color[used.ncolor]);
        used.ncolor++;
    }
    return used;
}

/* The game has bound the targets of r. */
static void cs_bind(const RecRenderTargets *r)
{
    if (!g_cs.option.on) {
        return;
    }
    const RecRenderTargets used = cs_targets(r);
    const bool had_one = g_cs.last.armed;
    o2n_cs_bind(&g_cs.last, &used, sizeof(used));
    g_cs.disarmed[OP_COUNT + CS_BY_BIND] += had_one && !g_cs.last.armed;
    g_cs.bound = true;
}

/* Whether a clear of the bound targets can be left out as a repeat. values:
   its n words, the first one tells which kind (2: depth and stencil). If
   not, it is the armed one from now on. */
static bool cs_repeat(const NvnReplayState *rs, const uint32_t *values, uint32_t n)
{
    if (!g_cs.option.on) {
        return false;
    }
    if (!(g_cs.bound && g_cs.scissor && rs->rt.set && rs->view.scissor0_set)) {
        cs_disarm(CS_BY_NOBIND);
        return false;
    }
    const RecRenderTargets used = cs_targets(&rs->rt.last);
    const bool had_one = g_cs.last.armed;
    const DkScissor *sc = &rs->view.scissor0;
    const O2nClearArea area = {sc->x, sc->y, sc->width, sc->height};
    const bool same =
        o2n_cs_clear(&g_cs.last, &used, sizeof(used), values, n * sizeof(*values), area);
    g_cs.of_depth = values[0] == 2;
    g_cs.skipped += same;
    g_cs.disarmed[OP_COUNT + CS_BY_CLEAR] += had_one && !same;
    return same;
}
