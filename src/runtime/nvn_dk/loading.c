/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* --- loading screen ------------------------------------------------------------------
 *
 * loading_screen = light or dark: while the game starts, its presents are
 * black but for a small figure in a corner. Until it draws a real picture,
 * ours goes over it, with a bar (o2n/loading.h has the rules and the drawing).
 * That moment is also the end of the start's reads ahead (o2n/romfs_start.h),
 * so the game's picture is looked at with loading_screen = off too.
 * loading_screen = ditto shows the game's own loading strip there, without a
 * bar, once it has been recorded (o2n/strip_file.h, and below), until then light.
 * Two copies of it: the CPU draws the bar into the one the GPU is done with.
 * The game's picture is looked at through a few of its texels, on every
 * LOAD_LOOK_EVERY-th present. When it is over, its memory goes. */
#define LOAD_LOOK_EVERY 4u
/* An error can cut commands off before their fence: so many presents after it
   the GPU is through with the memory they use, and it goes. */
#define ERROR_KEEPS 600u
/* The strip begins this far in, bright: the first present stays for seconds.
   When the game stops presenting, the strip goes on from where it was. */
#define DITTO_FROM_MS 1000u
#define DITTO_STEP_MS 100u
#define LOAD_BYTES (O2N_LOADING_PIXELS * 4u)
#define LOAD_SLOT ((LOAD_BYTES + DK_MEMBLOCK_ALIGNMENT - 1) & ~(DK_MEMBLOCK_ALIGNMENT - 1))
#define LOAD_LOOK_SIZE ((O2N_LOADING_GRID * GRID_STRIDE + 0xFFFu) & ~0xFFFu)

/* Looks at the game's picture: samples of it in a grid, one look at a time. */
typedef struct {
    DkMemBlock mem;
    Readback copy;
} GridLook;

static struct {
    DkMemBlock mem;
    GridLook look;
    DkImage img[2];
    DkFence fence[2];
    bool fenced[2], started, failed;
    bool draws; /* it has a picture to show */
    uint32_t cur;
    O2nLoading state;
    uint32_t *back; /* the picture's rows behind the bar */
    const O2nStrip *saved;  /* ditto's recording, NULL: it shows a picture */
    O2nStripPlace strip[2]; /* with ditto: what is on each copy, */
    uint64_t strip_ms, strip_at; /* its own time, and the start's when that was set */
    uint8_t *work;
    uint64_t first, presents, look_ms;
    uint32_t after_error; /* presents since */
} g_load;

static void grid_fini(GridLook *l)
{
    block_free(&l->mem);
    l->copy.under_way = false;
}

static void lscr_fini(void)
{
    block_free(&g_load.mem);
    grid_fini(&g_load.look);
    free(g_load.back);
    free(g_load.work);
    g_load.back = NULL;
    g_load.work = NULL;
    g_load.saved = NULL;
    g_load.fenced[0] = g_load.fenced[1] = false;
}

/* The GPU is done with copy i. */
static bool lscr_idle(uint32_t i)
{
    return !g_load.fenced[i] || dkFenceWait(&g_load.fence[i], 0) == DkResult_Success;
}

static bool lscr_make(void)
{
    /* Without a recording yet, ditto shows the light picture. */
    g_load.saved = g_o2n_gfx.loading_screen == O2N_LOADING_DITTO ? o2n_strip_saved() : NULL;
    const bool ditto = g_load.saved != NULL;
    const bool dark = g_o2n_gfx.loading_screen == O2N_LOADING_DARK;
    DkImageLayout layout;
    rgba_layout(&layout, DkImageFlags_Usage2DEngine | DkImageFlags_PitchLinear, O2N_LOADING_W,
                O2N_LOADING_H, O2N_LOADING_W * 4u);
    const DkMemBlockMaker block =
        block_maker(2 * LOAD_SLOT, DkMemBlockFlags_Image | DkMemBlockFlags_CpuCached |
                                       DkMemBlockFlags_GpuCached);
    if (dkImageLayoutGetSize(&layout) > LOAD_SLOT || !(g_load.mem = memblock_create(&block)) ||
        !(ditto ? (void *)(g_load.work = malloc(O2N_STRIP_BAND_MAX))
                : (void *)(g_load.back = malloc(O2N_LOADING_BAR_H * O2N_LOADING_W * 4u)))) {
        O2N_ERR("NVN: loading screen: no memory; the game's own picture stays");
        return false;
    }
    uint8_t *px = dkMemBlockGetCpuAddr(g_load.mem);
    if (ditto) {
        for (uint32_t i = 0; i < O2N_LOADING_PIXELS; i++) {
            ((uint32_t *)(void *)px)[i] = 0xff000000u;
        }
    } else if (!o2n_loading_unpack(dark ? loading_dark_bin : loading_light_bin,
                            dark ? loading_dark_bin_size : loading_light_bin_size,
                            (uint32_t *)(void *)px)) {
        O2N_ERR("NVN: loading screen: its picture is damaged; the game's own picture stays");
        return false;
    }
    memcpy(px + LOAD_SLOT, px, LOAD_BYTES);
    if (ditto) {
        g_load.strip_ms = DITTO_FROM_MS;
        for (uint32_t i = 0; i < 2; i++) {
            uint32_t *at = (uint32_t *)(void *)(px + i * LOAD_SLOT) + O2N_STRIP_Y * O2N_LOADING_W;
            while (o2n_strip_show(g_load.saved, &g_load.strip[i], at, g_load.work,
                                  DITTO_FROM_MS) == O2N_STRIP_CHANGED) {
            }
        }
    } else {
        memcpy(g_load.back, px + O2N_LOADING_BAR_Y * O2N_LOADING_W * 4u,
               O2N_LOADING_BAR_H * O2N_LOADING_W * 4u);
    }
    dkMemBlockFlushCpuCache(g_load.mem, 0, 2 * LOAD_SLOT);
    for (uint32_t i = 0; i < 2; i++) {
        dkImageInitialize(&g_load.img[i], &layout, g_load.mem, i * LOAD_SLOT);
    }
    return true;
}

/* Asks the GPU for the samples of t. */
static void grid_ask(NvnQueueHost *q, const NvnTexHost *t, GridLook *l)
{
    DkImageView v;
    dkImageViewDefaults(&v, &t->img);
    memset(dkMemBlockGetCpuAddr(l->mem), PROBE_FILL, LOAD_LOOK_SIZE);
    const DkGpuAddr to = dkMemBlockGetGpuAddr(l->mem);
    for (uint32_t i = 0; i < O2N_LOADING_GRID; i++) {
        texel_copy(q->cb, &v,
                   (2 * (i % O2N_LOADING_GRID_W) + 1) * t->width / (2 * O2N_LOADING_GRID_W),
                   (2 * (i / O2N_LOADING_GRID_W) + 1) * t->height / (2 * O2N_LOADING_GRID_H),
                   to + i * GRID_STRIDE);
    }
    readback_send(q->cb, &l->copy);
}

/* Whether sample i of a look is there and not black. */
static bool grid_lit(const GridLook *l, uint32_t i)
{
    const volatile uint8_t *at = dkMemBlockGetCpuAddr(l->mem);
    const uint32_t v = *(const volatile uint32_t *)(at + i * GRID_STRIDE);
    return v != PROBE_FILL * 0x01010101u && texel_sum(v) > 24;
}

/* What the look that was asked for has seen, once the GPU has written it. */
static void lscr_seen(void)
{
    if (!readback_landed(&g_load.look.copy)) {
        return;
    }
    uint32_t lit = 0;
    for (uint32_t i = 0; i < O2N_LOADING_GRID; i++) {
        lit += o2n_loading_counts(i) && grid_lit(&g_load.look, i);
    }
    const bool was = g_load.state.up;
    o2n_loading_look(&g_load.state, lit > 2, g_load.look_ms);
    if (g_load.state.up != was) {
        O2N_INFO("NVN: loading screen %s at %lu ms, present %lu (%u of the game's samples not "
                 "black)",
                 was ? "off" : "on again", LU(g_load.look_ms), LU(g_load.presents), lit);
    }
}

static void lscr_look(NvnQueueHost *q, const NvnTexHost *t, uint64_t ms)
{
    if (g_load.look.copy.under_way || g_load.presents % LOAD_LOOK_EVERY || !t->width ||
        !t->height) {
        return;
    }
    grid_ask(q, t, &g_load.look);
    g_load.look_ms = ms;
}

/* Copy `to` brought on to ms: the bar, or with ditto the strip. False: the
   recording is damaged. */
static bool lscr_paint(uint32_t to, uint64_t ms, uint32_t done)
{
    const uint32_t row = O2N_LOADING_W * 4u;
    uint8_t *px = (uint8_t *)dkMemBlockGetCpuAddr(g_load.mem) + to * LOAD_SLOT;
    if (g_load.saved) {
        const uint64_t since = ms - g_load.strip_at;
        g_load.strip_ms += since < DITTO_STEP_MS ? since : DITTO_STEP_MS;
        g_load.strip_at = ms;
        const O2nStripStep step =
            o2n_strip_show(g_load.saved, &g_load.strip[to],
                           (uint32_t *)(void *)(px + O2N_STRIP_Y * row), g_load.work,
                           g_load.strip_ms);
        if (step == O2N_STRIP_CHANGED) {
            dkMemBlockFlushCpuCache(g_load.mem, to * LOAD_SLOT + O2N_STRIP_Y * row,
                                    O2N_STRIP_H * row);
        }
        return step != O2N_STRIP_BAD;
    }
    static uint32_t bar[O2N_LOADING_BAR_W * O2N_LOADING_BAR_H];
    o2n_loading_bar(bar, g_load.back, g_o2n_gfx.loading_screen == O2N_LOADING_DARK, done, ms);
    const uint32_t first = O2N_LOADING_BAR_Y * row;
    for (uint32_t y = 0; y < O2N_LOADING_BAR_H; y++) {
        memcpy(px + first + y * row + O2N_LOADING_BAR_X * 4u, bar + y * O2N_LOADING_BAR_W,
               O2N_LOADING_BAR_W * 4u);
    }
    dkMemBlockFlushCpuCache(g_load.mem, to * LOAD_SLOT + first, O2N_LOADING_BAR_H * row);
    return true;
}

static void lscr_draw(NvnQueueHost *q, const DkImageView *screen, const NvnWinHost *w, uint64_t ms,
                      uint32_t done)
{
    const uint32_t to = !g_load.cur;
    if (lscr_idle(to)) {
        if (!lscr_paint(to, ms, done)) {
            O2N_ERR("NVN: loading screen: the recording is damaged; the game's own picture stays");
            g_load.draws = false;
            return;
        }
        g_load.cur = to;
    }
    DkImageView from;
    dkImageViewDefaults(&from, &g_load.img[g_load.cur]);
    const DkImageRect sr = {0, 0, 0, O2N_LOADING_W, O2N_LOADING_H, 1};
    const DkImageRect dr = {0, 0, 0, w->width, w->height, 1};
    dkCmdBufBarrier(q->cb, DkBarrier_Full, 0); /* the game's picture is copied first */
    dkCmdBufBlitImage(q->cb, &from, &sr, screen, &dr, DkBlitFlag_FilterLinear, 0);
    dkCmdBufSignalFence(q->cb, &g_load.fence[g_load.cur], false);
    g_load.fenced[g_load.cur] = true;
}

/* --- the loading strip is recorded ---------------------------------------------------
 *
 * loading_screen = ditto, and no recording yet: after the start, the game's
 * picture is looked at for the strip it shows while it loads a world. Then
 * the strip's rows of its presents, 30 a second at most, are copied into
 * slots in turn, for the thread of strip_file.c. */
#define STRIP_LOOK_EVERY 2u
#define STRIP_PITCH (O2N_LOADING_W * 4u)
#define STRIP_SLOT                                                                                \
    ((O2N_STRIP_PIXELS * 4u + DK_MEMBLOCK_ALIGNMENT - 1) & ~(DK_MEMBLOCK_ALIGNMENT - 1))

static struct {
    DkMemBlock mem;
    GridLook look;
    DkFence fence[O2N_STRIP_SLOTS];
    DkImage img[O2N_STRIP_SLOTS];
    uint32_t ms[O2N_STRIP_SLOTS];
    bool off, on;                /* on: the strip is there */
    uint32_t in, out, left_out;  /* pictures asked for, handed over, and without a free slot */
    uint64_t presents, first, last;
    uint32_t after_error; /* presents since */
} g_strip;

static void strip_fini(void)
{
    o2n_striprec_stop();
    block_free(&g_strip.mem);
    grid_fini(&g_strip.look);
    g_strip.on = false;
}

static bool strip_start(uint64_t now)
{
    DkImageLayout layout;
    rgba_layout(&layout, DkImageFlags_Usage2DEngine | DkImageFlags_PitchLinear, O2N_LOADING_W,
                O2N_STRIP_H, STRIP_PITCH);
    const DkMemBlockMaker block =
        block_maker(O2N_STRIP_SLOTS * STRIP_SLOT,
                    DkMemBlockFlags_Image | DkMemBlockFlags_CpuCached | DkMemBlockFlags_GpuCached);
    if (dkImageLayoutGetSize(&layout) > STRIP_SLOT || !(g_strip.mem = memblock_create(&block)) ||
        !o2n_striprec_start()) {
        block_free(&g_strip.mem);
        O2N_ERR("NVN: loading strip: no memory; it is not recorded in this run");
        return false;
    }
    for (uint32_t i = 0; i < O2N_STRIP_SLOTS; i++) {
        dkImageInitialize(&g_strip.img[i], &layout, g_strip.mem, i * STRIP_SLOT);
    }
    dkMemBlockFlushCpuCache(g_strip.mem, 0, O2N_STRIP_SLOTS * STRIP_SLOT);
    g_strip.in = g_strip.out = g_strip.left_out = 0;
    g_strip.first = g_strip.last = now;
    g_strip.on = true;
    O2N_INFO("NVN: loading strip: the game shows it; it is recorded");
    return true;
}

/* Hands over what the GPU has copied. */
static void strip_give(void)
{
    while (g_strip.out < g_strip.in) {
        const uint32_t s = g_strip.out % O2N_STRIP_SLOTS;
        if (dkFenceWait(&g_strip.fence[s], 0) != DkResult_Success) {
            return;
        }
        dkMemBlockFlushCpuCache(g_strip.mem, s * STRIP_SLOT, STRIP_SLOT);
        const uint8_t *px = (const uint8_t *)dkMemBlockGetCpuAddr(g_strip.mem) + s * STRIP_SLOT;
        o2n_striprec_give(s, (const uint32_t *)(const void *)px, g_strip.ms[s]);
        g_strip.out++;
    }
}

static void strip_copy(NvnQueueHost *q, const NvnTexHost *t, uint64_t now)
{
    const uint32_t s = g_strip.in % O2N_STRIP_SLOTS;
    if (g_strip.in - g_strip.out >= O2N_STRIP_SLOTS || !o2n_striprec_free(s)) {
        g_strip.left_out++;
        return;
    }
    DkImageView from, to;
    dkImageViewDefaults(&from, &t->img);
    from.format = nvn_window_raw_format(t->format); /* as the present copies it */
    dkImageViewDefaults(&to, &g_strip.img[s]);
    const uint32_t y = O2N_STRIP_Y * t->height / O2N_LOADING_H;
    const DkImageRect sr = {0, y, 0, t->width, O2N_STRIP_H * t->height / O2N_LOADING_H, 1};
    const DkImageRect dr = {0, 0, 0, O2N_LOADING_W, O2N_STRIP_H, 1};
    dkCmdBufBarrier(q->cb, DkBarrier_Full, 0);
    dkCmdBufBlitImage(q->cb, &from, &sr, &to, &dr, DkBlitFlag_FilterLinear, 0);
    dkCmdBufSignalFence(q->cb, &g_strip.fence[s], true);
    g_strip.ms[s] = (uint32_t)(armTicksToNs(now - g_strip.first) / 1000000u);
    g_strip.last = now;
    g_strip.in++;
}

/* A present, for what runs in a guard: its queue, whose commands so far copy
   the game's picture t onto the screen of window w. t NULL: it has none. */
typedef struct {
    NvnQueueHost *q;
    const DkImageView *screen;
    const NvnWinHost *w;
    const NvnTexHost *t;
} LscrPresent;

/* After the start. */
static void strip_record(void *present)
{
    NvnQueueHost *const q = ((const LscrPresent *)present)->q;
    const NvnTexHost *const t = ((const LscrPresent *)present)->t;
    const uint64_t now = armGetSystemTick();
    if (g_strip.on) {
        strip_give();
        if (!o2n_striprec_done()) {
            /* A little less than a step, or every other one of 60 a second is missed. */
            if (armTicksToNs(now - g_strip.last) >= (O2N_STRIP_STEP_MS - 5u) * 1000000ull ||
                !g_strip.in) {
                strip_copy(q, t, now);
            }
        } else if (g_strip.out == g_strip.in && o2n_striprec_over()) {
            O2N_INFO("NVN: loading strip: %u pictures copied, %u left out", g_strip.in,
                     g_strip.left_out);
            strip_fini();
        }
        return;
    }
    if (!g_strip.look.mem && !(g_strip.look.mem = probe_block(LOAD_LOOK_SIZE))) {
        g_strip.off = true;
        return;
    }
    if (g_strip.look.copy.under_way) {
        if (!readback_landed(&g_strip.look.copy)) {
            return;
        }
        bool lit[O2N_LOADING_GRID];
        for (uint32_t i = 0; i < O2N_LOADING_GRID; i++) {
            lit[i] = grid_lit(&g_strip.look, i);
        }
        if (o2n_strip_grid(lit)) {
            g_strip.off = !strip_start(now);
            return;
        }
    }
    if (g_strip.presents++ % STRIP_LOOK_EVERY == 0) {
        grid_ask(q, t, &g_strip.look);
    }
}

/* The first present: the reads ahead are counted from here on, and the screen
   is made if there is to be one. */
static void lscr_start(uint64_t now)
{
    g_load.started = true;
    g_load.first = now;
    o2n_loading_start(&g_load.state, o2n_start_reads_total());
    g_load.failed = !(g_load.look.mem = probe_block(LOAD_LOOK_SIZE));
    if (g_load.failed) {
        o2n_start_reads_end(false);
    }
    g_load.draws = !g_load.failed && g_o2n_gfx.loading_screen < O2N_LOADING_OFF && lscr_make();
    const bool ditto = g_o2n_gfx.loading_screen == O2N_LOADING_DITTO;
    O2N_INFO("NVN: loading screen: %s%s, %s after %lu ms",
             o2n_setting_word(O2N_WORDS_LOADING, (int)g_o2n_gfx.loading_screen),
             ditto && !g_load.saved ? " (not saved yet: light)" : "",
             g_load.draws ? "up" : "not shown",
             LU(armTicksToNs(armGetSystemTick() - now) / 1000000u));
}

/* A present of the start. */
static void lscr_step(void *present)
{
    const LscrPresent *const p = present;
    const uint64_t now = armGetSystemTick();
    if (!g_load.started) {
        lscr_start(now);
    }
    if (g_load.failed) {
        return;
    }
    const uint64_t ms = armTicksToNs(now - g_load.first) / 1000000u;
    lscr_seen();
    if (p->t) {
        lscr_look(p->q, p->t, ms);
    }
    g_load.presents++;
    const uint64_t bytes = __atomic_load_n(&g_o2n_romfs.bytes, __ATOMIC_RELAXED);
    const uint32_t done = o2n_loading_progress(&g_load.state, bytes, ms);
    __atomic_store_n(&g_o2n_gfx.starting, g_load.state.up, __ATOMIC_RELAXED);
    if (g_load.state.up && g_load.draws) {
        lscr_draw(p->q, p->screen, p->w, ms, done);
    }
}

/* A present after the start. True: the strip's recorder wants to see it. */
static bool lscr_over(const NvnTexHost *t)
{
    lscr_seen();
    if (g_load.look.mem && !g_load.look.copy.under_way && lscr_idle(0) && lscr_idle(1)) {
        O2N_INFO("NVN: loading screen: over, its memory is given back");
        lscr_fini();
        o2n_strip_drop();
        o2n_start_reads_end(true);
    }
    return !g_load.look.mem && t && t->width && t->height &&
           (g_strip.on || o2n_strip_wanted());
}

/* A present after an error ended it. */
static void lscr_failed(void)
{
    if (g_load.after_error < ERROR_KEEPS) {
        g_load.after_error++;
    } else if ((g_load.mem || g_load.look.mem) && lscr_idle(0) && lscr_idle(1)) {
        lscr_fini();
        o2n_strip_drop();
    }
}

/* A present after the strip's recording was given up. */
static void strip_failed(void)
{
    if (g_strip.after_error < ERROR_KEEPS) {
        g_strip.after_error++;
    } else if (g_strip.on || g_strip.look.mem) {
        strip_fini();
    }
}

/* In q's commands after the game's picture t (NULL: it has none). An error ends
   the loading screen, or the recording of the strip, and not the present. */
static void lscr_record(NvnQueueHost *q, const DkImageView *screen, const NvnWinHost *w,
                        const NvnTexHost *t)
{
    LscrPresent now = {q, screen, w, t};
    if (g_load.failed) {
        lscr_failed();
        return;
    }
    if (g_load.started && g_load.state.over) {
        if (g_strip.off) {
            strip_failed();
        } else if (lscr_over(t) &&
                   !guarded("the loading strip's recording", strip_record, &now)) {
            g_strip.off = true;
        }
    } else if (!guarded("the loading screen", lscr_step, &now)) {
        O2N_ERR("NVN: loading screen: off after that error");
        g_load.failed = true;
        __atomic_store_n(&g_o2n_gfx.starting, false, __ATOMIC_RELAXED);
        o2n_start_reads_end(false);
    }
}

/* What one picture on the screen was made of. */
typedef struct {
    uint32_t tslot; /* the window texture */
    bool copied;    /* it had an image */
} Shown;

/* The next swapchain image, and how long it was waited for. of_game: the
   wait is told to the game's side (o2n/gfx.h acq_wait), before the frame
   trace. */
static int present_acquire(NvnQueueHost *q, NvnWinHost *w, bool of_game)
{
    const uint64_t start = armGetSystemTick();
    const int img = image_take(q, w);
    const uint64_t waited = armGetSystemTick() - start;
    g_pres.waited.image += waited;
    if (of_game) {
        __atomic_store_n(&g_o2n_gfx.acq_wait, waited, __ATOMIC_RELAXED);
        __atomic_add_fetch(&g_o2n_gfx.acq_seq, 1, __ATOMIC_RELEASE);
    }
    nvn_ft_service(NVN_FT_SV_ACQUIRE, (uint32_t)(armTicksToNs(waited) / 1000u), (uint32_t)img);
    return img;
}

/* For a window texture without an image. */
static void present_grey(NvnQueueHost *q, const DkImageView *screen)
{
    static const float k_grey[4] = {0.1f, 0.1f, 0.1f, 1.0f};
    ONCE("NVN: dark grey is presented, as the game's window texture is without an image");
    rt_bind_own(q, screen);
    dkCmdBufClearColor(q->cb, 0, DkColorMask_RGBA, k_grey);
}

/* What the diagnostics take from a present of the game: the probe and the
   screen dump before it, if the GPU has them, and then its own. */
static void present_probes(NvnQueueHost *q, const NvnWinHost *w, const DkImageView *screen,
                           const NvnTexHost *image, const NvnTexHost *t, uint32_t tslot)
{
    const uint64_t n = w->presents + 1;
    probe_read();
    if (log_keeps(O2N_LOG_INFO)) { /* its lines are all that comes of it */
        probe_record(q, screen, w->width, w->height, w->height - OVL_H + 4, image, tslot, n);
    }
    shot_send();
    shot_record(q, w, t, tslot, n);
    crop_log(w);
}

/* One picture on the screen: window texture idx (dark grey if it has no
   image) with the strip over it, and for a present of the game the
   diagnostics that go with one. stall_ms: 0, or how long the game has not
   presented (o2n_nvn_show_stall). hold: the gated frames it ends (0: none). */
static Shown present_frame(NvnQueueHost *q, NvnWinHost *w, uint32_t idx, uint64_t stall_ms,
                           uint32_t hold)
{
    const bool of_game = !stall_ms;
    o2n_fgpace_asked();     /* before that wait: it is part of the delay */
    o2n_fgpace_hand_over(); /* with the interval it was made for */
    const bool fg = present_interval(w, stall_ms, hold);
    const bool timed = g_pic_timing && of_game;
    picture_follow(w);
    if (timed) {
        /* Sent before the image is taken: the queue waits for that one. */
        o2n_fgpace_start(g_nvn.dev);
        o2n_fgpace_images(w->nimg);
        ring_begin(q);
        o2n_fgpace_drawn(q->cb);
        ring_submit(q);
    }
    int img = present_acquire(q, w, of_game);

    const uint64_t waits = g_ring_use.waited;
    ring_begin(q);
    const uint32_t tslot = idx < NVN_WINDOW_TEXTURES ? w->tex[idx] : 0;
    const NvnTexHost *const t = nvn_tex_host(tslot);
    const NvnTexHost *const image = t && t->ok ? t : NULL;
    DkImageView screen;
    dkImageViewDefaults(&screen, &w->images[img]);
    if (image) {
        present_picture(q, w, image, fg, timed, &img, &screen);
    } else {
        present_grey(q, &screen);
    }
    lscr_record(q, &screen, w, image);
    ovl_record(q, &screen, w, stall_ms);
    bisect_record(q, &screen, w);
    if (of_game) {
        present_probes(q, w, &screen, image, t, tslot);
    }
    mk_present(q, 3);
    ring_submit(q);
    g_pres.waited.ring += g_ring_use.waited - waits; /* only what this present waited */

    const uint64_t start = armGetSystemTick();
    if (fg && g_fg_turns.now == O2N_FG_TURNS_HOLD) {
        o2n_fgpace_hold();
    } else if (fg && g_fg_turns.now == O2N_FG_TURNS_TIMES) {
        o2n_fgpace_time();
    }
    image_present(q, w, img);
    g_pres.waited.show += armGetSystemTick() - start;
    if (fg || timed) {
        o2n_fgpace_queued();
    } else {
        o2n_fgpace_break();
    }
    return (Shown){tslot, image != NULL};
}

/* For the stall banner (o2n_nvn_show_stall): what is on the screen, since when. */
static void present_seen(uint32_t qslot, uint32_t wslot, uint32_t idx, uint64_t now)
{
    if (!g_last_present.first) {
        g_last_present.first = now;
    }
    g_last_present.at = now;
    g_last_present.q = qslot;
    g_last_present.w = wslot;
    g_last_present.idx = idx;
    g_last_present.gpu_busy_logged = false;
}

static void fp_present(uint32_t qslot, uint32_t group, uint32_t steps);

/* What goes by the game's presents, at its n-th. group, steps: see
   fp_present. */
static void present_steps(uint32_t qslot, uint64_t n, uint32_t group, uint32_t steps)
{
    bisect_tick(n);
    /* The frame's timestamps, then the older reports that can be read. */
    fp_present(qslot, group, steps);
    ts_poll();
    if (g_o2n_fps.block) {
        o2n_fps_frame(g_o2n_fps.block, &g_o2n_fps.state, armGetSystemTick(),
                      armGetSystemTickFreq());
    }
    pass_present(n);
    cap_present(n);
    dd_present(n);
    big_idle(n);
    const uint32_t frame = __atomic_add_fetch(&g_o2n_gfx.frames, 1, __ATOMIC_RELAXED);
    early_trim(frame, O2N_PREMAP_WAIT);
}

/* NC_PRESENT, a present of the game, whose queue and window exist
   (present_valid): one picture, and everything that counts by presents. The
   call has the crop and the interval of the moment it was asked for, packed by
   nvn/present.c: queue slot, window slot, texture and interval in halves, the
   gated frames that end here and the steps of the game in it, and the crop's
   x, y, width and height, two to a word. */
static uint32_t present(const NvnCall *c)
{
    const uint32_t qslot = (uint32_t)c->a[0], wslot = (uint32_t)c->a[1];
    const uint32_t idx = (uint32_t)c->a[2], hold = NVN_PRESENT_HOLD(c->a[3]);
    NvnQueueHost *const q = &g_nvn.queues[qslot - 1];
    NvnWinHost *const w = &g_nvn.wins[wslot - 1];
    if (!w->sc || !q->q) {
        return k_fail;
    }
    /* Kept with the window: a stall present shows the same again. */
    w->shown_interval = (int32_t)(c->a[2] >> 32);
    _Static_assert(sizeof(w->shown_crop) == 2 * sizeof(c->a[0]), "two to a word");
    memcpy(w->shown_crop, &c->a[4], sizeof(w->shown_crop));
    const Shown shown = present_frame(q, w, idx, 0, hold);
    const uint64_t n = ++w->presents;
    g_shown_gen++;
    g_pres.images = w->nimg;
    present_steps(qslot, n, hold, NVN_PRESENT_STEPS(c->a[3]));
    const uint64_t now = armGetSystemTick();
    present_seen(qslot, wslot, idx, now);
    if (n % 64 == 0) {
        lists_flush(); /* often enough to outlive a crash, seldom enough for the card */
    }
    const bool power_of_two = !(n & (n - 1));
    if (n == 3 || power_of_two) {
        O2N_INFO("NVN: present %lu (texture slot %u, %s); deko3d errors up to now: %u, uptime %lu "
                 "ms",
                 LU(n), shown.tslot, shown.copied ? "copied" : "no image", g_dk_errors,
                 LU(armTicksToNs(now) / 1000000u));
    }
    return 0;
}
