/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* draw_timing: which frames are timed, and what is told of them (pacing.c g_ds
   has the marks). */

/* The block for a timed frame's marks, at the first one. */
static bool ds_ready(void)
{
    if (g_ds.marks.cpu) {
        return true;
    }
    if (!marks_make(&g_ds.marks, DS_REPORTS * DS_MARKS,
                    "NVN: draw timing is off, as it got no memory block for its timestamps")) {
        return false;
    }
    O2N_INFO("NVN: draw timing is on: each draw of one frame in %u gets a timestamp (%u marks "
             "at most), and the frame pacing summaries list those with the most GPU time",
             (unsigned)DS_EVERY, (unsigned)DS_MARKS);
    o2n_dt_init(&g_ds.dt);
    return true;
}

/* Adds up the timed frame, `age` presents after its own, or gives it up as the
   GPU takes too long. */
static void ds_collect(uint64_t age)
{
    static uint64_t ts[DS_MARKS], values[O2N_DT_CTRS][DS_MARKS];
    const uint64_t *const counters[O2N_DT_CTRS] = {values[0], values[1]};
    _Static_assert(O2N_DT_CTRS == 2, "one row of values each");
    marks_copy(ts, &g_ds.marks, 0, g_ds.n, true);
    marks_copy(values[0], &g_ds.marks, 1 * DS_MARKS, g_ds.n, false);
    marks_copy(values[1], &g_ds.marks, 2 * DS_MARKS, g_ds.n, false);
    const O2nDrawStamps stamps = {
        .n = g_ds.n, .ts = ts, .start = g_ds.start, .draw = g_ds.ent, .ctr = counters};
    const bool read = o2n_dt_charge(&g_ds.dt, &stamps);
    if (read || age > FP_RING) {
        g_ds.marks_read += read ? g_ds.n : 0;
        g_ds.dropped += !read;
        g_ds.state = DS_IDLE;
    }
}

/* A frame is over and g_now.frame starts: is it one to time? Not in the
   control slot, whose GPU time stands for a frame without reports; the
   diagnostics setting is not needed. The one timed before has to be read or
   given up first. */
static void ds_next_frame(void)
{
    const uint64_t frame = g_now.frame;
    if (g_ds.state != DS_IDLE) {
        const uint64_t age = frame - 1 - g_ds.frame;
        g_ds.state = DS_RECORDED;
        if (age >= FP_LAG) {
            ds_collect(age);
        }
    }
    const bool turn = frame % DS_EVERY == DS_EVERY / 2 && !fp_bare_turn(frame);
    if (!turn || !g_o2n_gfx.draw_timing || g_ds.state != DS_IDLE || !ds_ready()) {
        return;
    }
    marks_clear(&g_ds.marks, 0, DS_REPORTS * DS_MARKS);
    g_ds.state = DS_RECORDING;
    g_ds.frame = frame;
    g_ds.open = g_ds.full = false;
    g_ds.n = 0;
}

/* The draws that took the most GPU time in the nf frames of t. */
static void ds_draws_log(const O2nDrawTable *t, uint64_t nf)
{
    uint16_t order[DS_LINES];
    const uint32_t draws = o2n_dt_order(t, order, DS_LINES);
    for (uint32_t i = 0; i < draws; i++) {
        const O2nDrawEnt *const e = &t->e[order[i]];
        const uint64_t part = t->busy ? e->ticks * 100 / t->busy : 0;
        char pass[72];
        fp_pass_name(e->pass, pass, sizeof(pass));
        O2N_INFO("frame pacing:   %lu.%02lu ms a frame (%lu%%) for %lu.%lu draws in %s, vs %016lx "
                 "ps %016lx, with %luk vertex and %luk pixel shader invocations a frame",
                 HUNDREDTHS(gpu_ms100(e->ticks, nf)), UL(part), TENTHS(e->draws * 10 / nf), pass,
                 UL(e->vs), UL(e->ps), UL(e->ctr[O2N_DT_CTR_VS] / nf / 1000),
                 UL(e->ctr[O2N_DT_CTR_FS] / nf / 1000));
    }
}

/* Then the passes: one with many pairs of shaders (a G-buffer) is spread over
   many draw lines. */
static void ds_passes_log(const O2nDrawTable *t, uint64_t nf)
{
    static O2nDrawPassSum passes[256];
    uint64_t in_draws = 0;
    const uint32_t np = o2n_dt_by_pass(t, passes, &in_draws);
    const uint64_t rest = t->busy > in_draws ? t->busy - in_draws : 0;
    O2N_INFO("frame pacing: GPU time by pass in the same frames, most first: all draws of a pass, "
             "or a compute shader's dispatches as its draws. Clears, copies and other work took "
             "%lu.%02lu ms a frame",
             HUNDREDTHS(gpu_ms100(rest, nf)));
    const O2nDrawPassSum *const end = passes + (np < DS_PASS_LINES ? np : DS_PASS_LINES);
    for (const O2nDrawPassSum *p = passes; p < end; p++) {
        char pass[72];
        fp_pass_name(p->pass, pass, sizeof(pass));
        O2N_INFO("frame pacing:   %s took %lu.%02lu ms a frame (%lu%%) for %lu.%lu draws by %u "
                 "shader pairs, which ran %luk times a frame for vertices and %luk times for "
                 "pixels",
                 pass, HUNDREDTHS(gpu_ms100(p->ticks, nf)),
                 UL(t->busy ? p->ticks * 100 / t->busy : 0), TENTHS(p->draws * 10 / nf),
                 p->entries, UL(p->ctr[O2N_DT_CTR_VS] / nf / 1000),
                 UL(p->ctr[O2N_DT_CTR_FS] / nf / 1000));
    }
}

/* The summary's part about draws. */
static void ds_window_log(void)
{
    if (!g_o2n_gfx.draw_timing || g_ds.marks.failed) {
        return;
    }
    O2nDrawTable *const t = &g_ds.dt;
    const uint64_t nf = t->frames;
    if (!nf) {
        O2N_INFO("frame pacing: GPU time by draw: no frame was timed and read since the last "
                 "summary (%lu dropped so far)",
                 UL(g_ds.dropped));
        return;
    }
    O2N_INFO_LONG("frame pacing: GPU time by draw (draw_timing), most first, from %lu frames with "
                  "a timestamp at each draw. They had %lu marks each, which slow them: the GPU "
                  "was busy for %lu.%02lu ms a frame. %lu draws were not timed; dropped so far: "
                  "%lu frames",
                  UL(nf), UL(g_ds.marks_read / nf), HUNDREDTHS(gpu_ms100(t->busy, nf)), UL(t->lost),
                  UL(g_ds.dropped));
    ds_draws_log(t, nf);
    ds_passes_log(t, nf);
    o2n_dt_reset(t, fp_keep_after());
    g_ds.marks_read = 0;
}
