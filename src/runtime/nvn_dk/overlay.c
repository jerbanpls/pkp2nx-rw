/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* --- status overlay ------------------------------------------------------------------
 *
 * With overlay = on, text along the bottom edge of the picture: frame count,
 * rates, memory, the end of the log. It is drawn by the CPU with libnx's
 * console font, into two buffers in turn, and copied by the GPU onto the
 * swapchain image once the game's picture is there. If no present comes for
 * OVL_STALL_NS, o2n_nvn_show_stall presents the old picture once more from the
 * service thread, now with a banner that says the game has stalled. */
enum { ROW_STATUS, ROW_RATES, ROW_MEMORY, ROW_LOG, OVL_ROWS = 8 }; /* the log has the rest */
#define OVL_LOG_LINES (OVL_ROWS - ROW_LOG)
#define OVL_W O2N_OUTPUT_WIDTH /* the smaller picture's */
#define OVL_H (O2N_GLYPH_H * OVL_ROWS)
#define OVL_COLS (OVL_W / O2N_GLYPH_W)
_Static_assert(OVL_H <= O2N_OUTPUT_HEIGHT, "the strip is on every picture");
#define OVL_SLOT ((OVL_W * 4u * OVL_H + 0xfffu) & ~0xfffu) /* bytes of a buffer */
#define OVL_STALL_NS 1000000000ull /* no present for so long: the game stalls */
#define OVL_RATE_NS 1000000000ull /* the rates are of at least so long */
#define OVL_REDRAW_NS 250000000ull

/* A 0xRRGGBB colour as an opaque RGBA8 texel. */
#define OVL_RGB(c) (0xff000000u | ((c) & 0xffu) << 16 | ((c) & 0xff00u) | ((c) >> 16 & 0xffu))
#define INK_WHITE OVL_RGB(0xFFFFFF)
#define INK_BLACK OVL_RGB(0x000000)
#define INK_TEXT OVL_RGB(0xD8DEE8)
#define INK_LOG OVL_RGB(0x9AA4B2)
#define INK_ALARM OVL_RGB(0xFF8A80)
#define PAPER OVL_RGB(0x0E1116)
#define PAPER_STATUS OVL_RGB(0x1D3557)
#define PAPER_STALL OVL_RGB(0x8A5A00)

/* The letters of the strip and of the bisect label: libnx's console font,
   looked for once in the life of the process. */
static struct {
    O2nFont font;
    bool looked;
} g_letters;

static bool letters_ready(void)
{
    O2nFont *f = &g_letters.font;
    if (g_letters.looked) {
        return f->glyphs != NULL;
    }
    g_letters.looked = true;
    const PrintConsole *const c = consoleGetDefault();
    if (!c || !c->font.gfx || c->font.tileWidth != O2N_GLYPH_W ||
        c->font.tileHeight != O2N_GLYPH_H) {
        O2N_ERR("NVN: no overlay: its letters are libnx's console font, whose size is not the "
                "16x16 expected");
        return false;
    }
    f->glyphs = c->font.gfx;
    f->first = c->font.asciiOffset;
    f->count = c->font.numChars;
    return true;
}

/* Pictures the CPU draws and the GPU copies onto the screen, after the game's. */
typedef struct {
    DkMemBlock mem;
    bool failed; /* no memory, or an error: off until the device reset */
} Drawing;

/* Both sides cache the memory, so what was drawn is flushed. */
static bool drawing_make(Drawing *d, uint32_t size)
{
    const DkMemBlockMaker maker =
        block_maker(size, DkMemBlockFlags_CpuCached | DkMemBlockFlags_GpuCached);
    d->mem = memblock_create(&maker);
    d->failed = !d->mem;
    return !d->failed;
}

static void drawing_fini(Drawing *d)
{
    block_free(&d->mem);
    d->failed = false;
}

/* A copy of the w x h texels at byte `from` to x 0, y of the screen. done: a
   fence after it, or NULL. */
typedef struct {
    DkCmdBuf cb;
    const DkImageView *screen;
    uint32_t from, y, w, h;
    DkFence *done;
    const Drawing *of;
} DrawingCopy;

static void drawing_copy_job(void *ctx)
{
    const DrawingCopy *const c = ctx;
    const DkCopyBuf texels = copy_buf(dkMemBlockGetGpuAddr(c->of->mem) + c->from, 0, 0);
    const DkImageRect at = {0, c->y, 0, c->w, c->h, 1};
    dkCmdBufBarrier(c->cb, DkBarrier_Full, 0); /* the game's picture is copied first */
    dkCmdBufCopyBufferToImage(c->cb, &texels, c->screen, &at, 0);
    if (c->done) {
        dkCmdBufSignalFence(c->cb, c->done, false);
    }
}

/* With a guard of its own: an error (false) costs the drawing, not every
   present from here on. */
static bool drawing_copy(Drawing *d, const char *what, DrawingCopy c)
{
    c.of = d;
    if (!guarded(what, drawing_copy_job, &c)) {
        d->failed = true;
    }
    return !d->failed;
}

/* The strip's buffers. */
static struct {
    Drawing drawing; /* both of them */
    struct {
        DkFence done;
        bool copied; /* so `done` was signalled */
    } buf[2];
    uint32_t cur;     /* the one the GPU copies next */
    bool drawn;       /* that one has a picture, */
    uint64_t drawn_at; /* made at */
} g_ovl;

/* The numbers in it. */
typedef struct {
    uint64_t tick, svc, ipc, presents, draws, rom_reads, rom_bytes;
} OvlCounts;
static struct {
    /* Taken every OVL_RATE_NS: the counters then, and the rates since the
       time before (a 10 in the name: in tenths). */
    OvlCounts at;
    uint32_t fps10, draws10, svc_s, ipc_s, rreads_s, rmb10_s;
    uint64_t rt_heap, rt_arena; /* the runtime's own heap and GPU arena */
    /* The process's memory at the last redraw, and the least that was free. */
    ProcMem mem;
    uint64_t mem_low_free;
} g_ovl_nums;

/* The game's last present, for the stall banner: o2n_nvn_show_stall shows its
   picture again. */
static struct {
    uint32_t q, w, idx;     /* queue and window slot (0: none yet), window texture */
    uint64_t at, first;     /* when it was, and the first one */
    uint64_t repeat_at;     /* the last stall present, */
    uint64_t repeats;       /* and how many there were */
    bool gpu_busy_logged;   /* in this stall */
} g_last_present;

/* n in ns nanoseconds as a rate a second, scaled; it stops at the top. */
static uint32_t per_second(uint64_t n, uint64_t ns, uint32_t scale)
{
    const uint64_t rate = ns ? n * scale * 1000000000ull / ns : 0;
    return rate < UINT32_MAX ? (uint32_t)rate : UINT32_MAX;
}

static void ovl_rates(uint64_t now, uint64_t presents)
{
    const OvlCounts was = g_ovl_nums.at;
    const uint64_t ns = armTicksToNs(now - was.tick);
    if (was.tick && ns < OVL_RATE_NS) {
        return;
    }
    OvlCounts at = {.tick = now, .presents = presents};
    at.svc = __atomic_load_n(&g_o2n_gate_stats.svc_calls, __ATOMIC_RELAXED);
    at.ipc = o2n_ipc_totals().calls;
    at.rom_reads = __atomic_load_n(&g_o2n_romfs.reads, __ATOMIC_RELAXED);
    at.rom_bytes = __atomic_load_n(&g_o2n_romfs.bytes, __ATOMIC_RELAXED);
    for (uint32_t i = 0; i < NVN_MAX_QUEUES; i++) {
        at.draws += g_nvn.queues[i].draws;
    }
    if (was.tick) {
        const uint64_t frames = at.presents - was.presents;
        g_ovl_nums.svc_s = per_second(at.svc - was.svc, ns, 1);
        g_ovl_nums.ipc_s = per_second(at.ipc - was.ipc, ns, 1);
        g_ovl_nums.fps10 = per_second(frames, ns, 10);
        g_ovl_nums.draws10 = frames ? (uint32_t)((at.draws - was.draws) * 10 / frames) : 0;
        g_ovl_nums.rreads_s = per_second(at.rom_reads - was.rom_reads, ns, 1);
        g_ovl_nums.rmb10_s = per_second((at.rom_bytes - was.rom_bytes) / 100000u, ns, 1);
    }
    g_ovl_nums.at = at;
    g_ovl_nums.rt_heap = (uint64_t)mallinfo().uordblks;
    g_ovl_nums.rt_arena = arena_in_use();
}

static uint64_t ovl_free(void)
{
    const ProcMem *const m = &g_ovl_nums.mem;
    return m->total > m->used ? m->total - m->used : 0;
}

/* What the kernel says of the process's memory (its total is what it lets
   the process map, so what counts for running out). */
static void ovl_memory(void)
{
    const bool first = !g_ovl_nums.mem.total;
    (void)process_memory(&g_ovl_nums.mem);
    if (first || ovl_free() < g_ovl_nums.mem_low_free) {
        g_ovl_nums.mem_low_free = ovl_free();
    }
}

/* A row of the strip: the text, cut at its width, on a background as wide. */
static __attribute__((format(printf, 5, 6))) void
ovl_row(uint32_t *px, uint32_t row, uint32_t ink, uint32_t paper, const char *fmt, ...)
{
    char cells[OVL_COLS + 1];
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    o2n_vsnprintf(cells, sizeof(cells), fmt, ap);
    __builtin_va_end(ap);
    const size_t len = o2n_strnlen(cells, OVL_COLS);
    memset(cells + len, ' ', OVL_COLS - len);
    cells[OVL_COLS] = 0;
    const O2nCanvas strip = {px, OVL_W, OVL_W, OVL_H};
    o2n_draw_text(&strip, 0, row * O2N_GLYPH_H, cells, &g_letters.font, ink, paper);
}

/* The first row: how the game runs, or since when it does not. */
static void ovl_status(uint32_t *px, uint64_t frame, uint64_t stall_ms, uint64_t now)
{
    if (stall_ms) {
        ovl_row(px, ROW_STATUS, INK_WHITE, PAPER_STALL,
                " NO NEW FRAME FROM THE GAME FOR %lu s (last frame %lu)  GPU errors %u",
                LU(stall_ms / 1000), LU(frame), g_dk_errors);
        return;
    }
    const uint64_t first = g_last_present.first;
    const uint64_t run = first ? armTicksToNs(now - first) / 1000000000ull : 0;
    const uint32_t fps = g_ovl_nums.fps10, draws = g_ovl_nums.draws10;
    ovl_row(px, ROW_STATUS, INK_WHITE, PAPER_STATUS,
            " PKP2NX %lu:%02lu  frame %lu  %u.%u fps  %u.%u draws/frame  GPU errors %u",
            LU(run / 60), LU(run % 60), LU(frame), fps / 10, fps % 10, draws / 10, draws % 10,
            g_dk_errors);
}

/* The rows of the log's end, the newest last. */
static void ovl_log_rows(uint32_t *px)
{
    char recent[OVL_LOG_LINES][OVL_COLS + 1];
    const size_t n = o2n_log_recent(recent[0], sizeof(recent[0]), OVL_LOG_LINES);
    for (uint32_t i = 0; i < OVL_LOG_LINES; i++) {
        const char *const line = i < n ? recent[i] : "";
        ovl_row(px, ROW_LOG + i, *line == 'E' ? INK_ALARM : INK_LOG, PAPER, "%s", line);
    }
}

static void ovl_render(uint32_t *px, const NvnWinHost *w, uint64_t stall_ms, uint64_t now)
{
    ovl_memory();
    ovl_status(px, w->presents, stall_ms, now);
    const uint32_t rmb = g_ovl_nums.rmb10_s;
    ovl_row(px, ROW_RATES, INK_TEXT, PAPER,
            " game %u svc/s  %u IPC/s  RomFS %u reads/s %u.%u MB/s  shaders %u", g_ovl_nums.svc_s,
            g_ovl_nums.ipc_s, g_ovl_nums.rreads_s, rmb / 10, rmb % 10, g_shaders_loaded);
    const uint64_t left = ovl_free();
    /* Warns when free memory falls below what the GPU maps leave the game. */
    ovl_row(px, ROW_MEMORY, left < map_headroom() ? INK_ALARM : INK_TEXT, PAPER,
            " memory %lu/%lu MiB used  free %lu (lowest %lu)  runtime heap %lu + GPU %lu MiB",
            LU(g_ovl_nums.mem.used >> 20), LU(g_ovl_nums.mem.total >> 20), LU(left >> 20),
            LU(g_ovl_nums.mem_low_free >> 20), LU(g_ovl_nums.rt_heap >> 20),
            LU(g_ovl_nums.rt_arena >> 20));
    ovl_log_rows(px);
}

/* Has the strip its two buffers? */
static bool ovl_ready(void)
{
    if (g_ovl.drawing.mem) {
        return true;
    }
    if (!drawing_make(&g_ovl.drawing, 2 * OVL_SLOT)) {
        O2N_ERR("NVN: overlay: the status strip stays off, as it got no memory block");
        return false;
    }
    O2N_INFO("NVN: overlay = on: every picture has a status strip of %ux%u at its bottom", OVL_W,
             OVL_H);
    return true;
}

/* The GPU does not copy buffer i just now. */
static bool ovl_idle(uint32_t i)
{
    return !g_ovl.buf[i].copied || dkFenceWait(&g_ovl.buf[i].done, 0) == DkResult_Success;
}

/* Draws the strip anew into the buffer that is not shown, if the GPU is done
   with that one; else it stays as it is for now. */
static void ovl_redraw(const NvnWinHost *w, uint64_t stall_ms, uint64_t now)
{
    const uint32_t to = g_ovl.drawn ? g_ovl.cur ^ 1 : 0, at = to * OVL_SLOT;
    if (!ovl_idle(to)) {
        return;
    }
    uint8_t *const px = (uint8_t *)dkMemBlockGetCpuAddr(g_ovl.drawing.mem) + at;
    ovl_render((uint32_t *)(void *)px, w, stall_ms, now);
    dkMemBlockFlushCpuCache(g_ovl.drawing.mem, at, OVL_SLOT);
    g_ovl.drawn_at = now;
    g_ovl.cur = to;
    g_ovl.drawn = true;
}

/* Copies the strip to the bottom of the screen. */
static void ovl_copy(DkCmdBuf cb, const DkImageView *screen, uint32_t screen_h)
{
    const uint32_t cur = g_ovl.cur;
    const DrawingCopy strip = {.cb = cb, .screen = screen, .from = cur * OVL_SLOT,
                               .y = screen_h - OVL_H, .w = OVL_W, .h = OVL_H,
                               .done = &g_ovl.buf[cur].done};
    if (drawing_copy(&g_ovl.drawing, "the overlay's status strip", strip)) {
        g_ovl.buf[cur].copied = true;
    } else {
        O2N_ERR("NVN: overlay: that error ends the status strip");
    }
}

/* The strip over the bottom of the swapchain image, in q's commands after
   the game's picture. stall_ms: with the stall banner, unless 0. */
static void ovl_record(NvnQueueHost *q, const DkImageView *screen, const NvnWinHost *w,
                       uint64_t stall_ms)
{
    if (!g_o2n_gfx.overlay || g_ovl.drawing.failed || w->width < OVL_W || w->height < OVL_H ||
        !letters_ready() || !ovl_ready()) {
        return;
    }
    const uint64_t now = armGetSystemTick();
    ovl_rates(now, w->presents);
    if (!g_ovl.drawn || stall_ms || armTicksToNs(now - g_ovl.drawn_at) >= OVL_REDRAW_NS) {
        ovl_redraw(w, stall_ms, now);
    }
    if (g_ovl.drawn) {
        ovl_copy(q->cb, screen, w->height);
    }
}

/* gpu_bisect's label in the picture's top-left corner: "P <phase>" at twice
   the font's size and, for scripts that read recordings, a row of BIS_BIT
   wide blocks under it, one for each bit of the phase from bit 0 (white: 1).
   All phases' labels are drawn once. */
#define BIS_COLS 6u /* characters, at twice the font's size */
#define BIS_TEXT_H (2u * O2N_GLYPH_H)
#define BIS_H (BIS_TEXT_H + 8u) /* with the blocks */
#define BIS_W (2u * O2N_GLYPH_W * BIS_COLS)
#define BIS_SLOT ((BIS_W * 4u * BIS_H + 0xfffu) & ~0xfffu) /* bytes of a label */
#define BIS_BIT 32u
#define BIS_BITS 5u
_Static_assert(BIS_W <= O2N_OUTPUT_WIDTH && BIS_H <= O2N_OUTPUT_HEIGHT, "a label on every picture");
_Static_assert(BIS_BITS * BIS_BIT <= BIS_W, "the bits fit the label");

static Drawing g_labels; /* those of all phases */

static void bisect_label(uint32_t *px, uint32_t phase)
{
    enum { W = BIS_COLS * O2N_GLYPH_W };
    static uint32_t text[O2N_GLYPH_H][W];
    char t[BIS_COLS + 1];
    o2n_snprintf(t, sizeof(t), "P %-4u", phase);
    const O2nCanvas label = {&text[0][0], W, W, O2N_GLYPH_H};
    o2n_draw_text(&label, 0, 0, t, &g_letters.font, INK_WHITE, INK_BLACK);
    for (uint32_t y = 0; y < BIS_H; y++) {
        for (uint32_t x = 0; x < BIS_W; x++) {
            if (y < BIS_TEXT_H) {
                *px++ = text[y / 2][x / 2];
            } else {
                const uint32_t bit = x / BIS_BIT;
                *px++ = bit < BIS_BITS && (phase >> bit & 1) ? INK_WHITE : INK_BLACK;
            }
        }
    }
}

/* Makes the labels, at their first use. */
static void bisect_draw(void)
{
    const uint32_t size = g_bisect_phases * BIS_SLOT;
    if (!drawing_make(&g_labels, size)) {
        O2N_ERR("NVN: bisect: the pictures will not say their phase, as the labels got no memory");
        return;
    }
    uint8_t *const labels = dkMemBlockGetCpuAddr(g_labels.mem);
    for (uint32_t at = 0; at < size; at += BIS_SLOT) {
        bisect_label((uint32_t *)(void *)(labels + at), at / BIS_SLOT);
    }
    dkMemBlockFlushCpuCache(g_labels.mem, 0, size);
}

/* The label of the phase the picture was drawn in, in q's commands after the
   game's picture. */
static void bisect_record(NvnQueueHost *q, const DkImageView *screen, const NvnWinHost *w)
{
    const bool fits = w->width >= BIS_W && w->height >= BIS_H;
    if (!g_bisect_n || !fits || g_labels.failed || !letters_ready()) {
        return;
    }
    if (!g_labels.mem) {
        bisect_draw();
    }
    const DrawingCopy label = {.cb = q->cb, .screen = screen, .from = g_bisect_phase * BIS_SLOT,
                               .w = BIS_W, .h = BIS_H};
    if (g_labels.mem && !drawing_copy(&g_labels, "the bisect phase label", label)) {
        O2N_ERR("NVN: bisect: that error ends the phase label");
    }
}

/* Device reset: what is on the screen goes, and counts from new. The letters
   stay. */
static void bisect_fini(void)
{
    drawing_fini(&g_labels);
}

static void ovl_fini(void)
{
    drawing_fini(&g_ovl.drawing);
    memset(&g_ovl, 0, sizeof(g_ovl));
    memset(&g_ovl_nums, 0, sizeof(g_ovl_nums));
    memset(&g_last_present, 0, sizeof(g_last_present));
}

/* o2n_up_present in a guard; false: deko3d refused it, or it did not run. A
   function of its own, so that after a jump back no local of it is read. */
static __attribute__((noinline)) bool upscale_run(const NvnUpWork *w, NvnUpFences *f)
{
    NvnGuard guard;
    if (GUARD_TRY(&guard)) {
        guard_log("the present upscaler");
        o2n_up_failed();
        O2N_ERR("NVN: upscale: that error ends it: presents are stretched by the 2D engine");
        return false;
    }
    const bool ok = o2n_up_present(w, f);
    GUARD_END(&guard);
    return ok;
}

/* The present upscaler (o2n/upscale.h, nvn_upscale.c) in place of the blit:
   it fills the picture's part of swapchain image img from the crop sr of
   window texture t, on a queue of its own. The frame's commands so far are
   submitted with a fence that queue waits for, and the game's queue goes on
   once the upscaler's fence is signalled; none of its state is touched.
   False: nothing was done, the caller blits. */
static bool present_upscale(NvnQueueHost *q, const NvnWinHost *w, const NvnTexHost *t,
                            const DkImageRect *sr, int img)
{
    static NvnUpFences fences;
    const O2nUpRect from = {sr->x, sr->y, sr->width, sr->height};
    const O2nUpRect to = whole_rect(w->width, w->height);
    const uint32_t mode = g_o2n_gfx.upscale;
    if (!mode || (uint32_t)img >= w->nimg || !o2n_up_wants(mode, from, to, t->format)) {
        return false;
    }
    const NvnUpWork work = {
        .mode = mode,
        .from = up_picture(t, from),
        .to = {.img = &w->images[img], .w = w->img_w, .h = w->img_h, .part = to}};
    dkCmdBufSignalFence(q->cb, &fences.before, true);
    ring_submit(q);
    const bool ok = upscale_run(&work, &fences);
    ring_begin(q);
    if (ok) {
        dkCmdBufWaitFence(q->cb, &fences.done);
    }
    return ok;
}

/* Frame generation for one game frame (o2n/lsfg.h): the frame goes into
   the session's history image the way it would go to the swapchain (the
   upscaler, else the 2D engine's stretch), then the passes run on the
   frame generation queue between two fences. Returns the history image
   (the game frame at the swapchain's size) and sets *gen to the generated
   frame, or NULL while the history fills; NULL: nothing done, the caller
   presents as usual. On any error frame generation is off for the run. */
/* Frame generation's CPU time by step, in microseconds over the frame gen diag line's 600 frames:
   the present upscaler (its submit included), the game queue's submit before the passes, the passes'
   recording and submit (o2n_lsfg_run), the status file, and the whole of fg_frame. */
static uint64_t g_fgt_up_us, g_fgt_sub_us, g_fgt_run_us, g_fgt_stat_us, g_fgt_all_us;

static inline uint64_t fgt_us(uint64_t t0)
{
    return armTicksToNs(armGetSystemTick() - t0) / 1000u;
}

static const DkImage *fg_frame(NvnQueueHost *q, NvnWinHost *w, const NvnTexHost *t,
                               const DkImageView *sv, const DkImageRect *sr, const DkImage **gen)
{
    *gen = NULL;
    const uint64_t fgt0 = armGetSystemTick();
    if (!o2n_lsfg_setup(g_nvn.dev, w->width, w->height)) {
        g_frame_gen_on = false;
        return NULL;
    }
    const DkImage *hist = o2n_lsfg_history();
    if (!hist) {
        g_frame_gen_on = false;
        return NULL;
    }
    static NvnUpFences up;
    static DkFence fg_before, fg_done;
    const O2nUpRect whole = whole_rect(w->width, w->height);
    const NvnUpWork work = {
        .mode = g_o2n_gfx.upscale,
        .from = up_picture(t, (O2nUpRect){sr->x, sr->y, sr->width, sr->height}),
        .to = {.img = hist, .w = w->width, .h = w->height, .part = whole}};
    bool filled = false;
    const uint64_t fgt_up0 = armGetSystemTick();
    if (work.mode && o2n_up_wants(work.mode, work.from.part, whole, t->format)) {
        dkCmdBufSignalFence(q->cb, &up.before, true);
        ring_submit(q);
        NvnGuard g;
        if (GUARD_TRY(&g)) {
            guard_log("the present upscaler (frame gen)");
            o2n_up_failed();
        } else {
            filled = o2n_up_present(&work, &up);
            GUARD_END(&g);
        }
        ring_begin(q);
        if (filled) {
            dkCmdBufWaitFence(q->cb, &up.done);
        }
    }
    g_fgt_up_us += fgt_us(fgt_up0);
    if (!filled) {
        DkImageView hv;
        dkImageViewDefaults(&hv, hist);
        const DkImageRect dr = {0, 0, 0, w->width, w->height, 1};
        dkCmdBufBlitImage(q->cb, sv, sr, &hv, &dr, DkBlitFlag_FilterLinear, 0);
    }
    dkCmdBufSignalFence(q->cb, &fg_before, true);
    const uint64_t fgt_sub0 = armGetSystemTick();
    ring_submit(q);
    g_fgt_sub_us += fgt_us(fgt_sub0);
    volatile bool ok = false;
    NvnGuard g;
    if (GUARD_TRY(&g)) {
        guard_log("frame generation");
    } else {
        const uint64_t fgt_run0 = armGetSystemTick();
        ok = o2n_lsfg_run(&fg_before, &fg_done, gen);
        g_fgt_run_us += fgt_us(fgt_run0);
        GUARD_END(&g);
    }
    const uint64_t fgt_stat0 = armGetSystemTick();
    o2n_lsfg_flush_status();
    g_fgt_stat_us += fgt_us(fgt_stat0);
    ring_begin(q);
    if (ok) {
        dkCmdBufWaitFence(q->cb, &fg_done);
        g_fgt_all_us += fgt_us(fgt0);
        return hist;
    }
    /* Off: once this queue's work (and the upscaler's into the history
       image) is done, the session's memory goes; the caller presents the
       frame as usual. */
    *gen = NULL;
    ring_submit(q);
    dkQueueWaitIdle(q->q);
    o2n_lsfg_off();
    g_frame_gen_on = false;
    ring_begin(q);
    return NULL;
}

/* Presents by the interval they set (1, 2, 3, 4 and more; frame pacing
   report), and how often it changed: the log line for that stops after 8. */
static struct {
    uint64_t by[5]; /* 0 is none */
    uint64_t changes;
} g_sc_intervals;

/* Whether frame generation (o2n/lsfg.h) makes two presents of one refresh out
   of a present with this interval, the generated frame first: a game present
   that stays for 2 refreshes at the 30 fps limit, by an interval of 2 (the
   present gate) or by the game thread's wait before each present (interval 1
   with fps_limit; not g_nvn_gpu_time.fps, which is set only while the runtime feeds a
   resolution controller), with a third swapchain image. */
static bool present_generates(const NvnWinHost *w, uint64_t stall_ms, int32_t interval)
{
    static uint32_t told;
    if (!g_frame_gen_on) {
        return false;
    }
    /* Not over the loading screen: generated pictures would lack it. */
    const bool shown = !stall_ms && !__atomic_load_n(&g_o2n_gfx.starting, __ATOMIC_RELAXED);
    const bool two = interval == 2 || (interval == 1 && g_o2n_gfx.fps_limit == 30);
    if (shown && two && w->nimg >= 3) {
        return true;
    }
    if (told < 3) {
        told++;
        O2N_INFO("NVN: frame gen: not this present (%lu): stall %lu ms, swapchain images %u, "
                 "interval %d, fps_limit %u",
                 LU(w->presents) + 1, LU(stall_ms), w->nimg, interval, g_o2n_gfx.fps_limit);
    }
    return false;
}

/* The interval of this present, in refreshes, set on the swapchain. The
   game's own (nvnWindowSetPresentInterval takes effect at the next present),
   or hold, the gated frames it ends, when that is more: a game that leaves
   frames out while its interval stays 1 would run hold steps in fewer
   refreshes and be too fast.
     Returns present_generates' answer: the two presents of a generated frame
   have an interval of 1. */
static bool present_interval(NvnWinHost *w, uint64_t stall_ms, uint32_t hold)
{
    static uint32_t told;
    int32_t want = w->shown_interval < 1 ? 1 : w->shown_interval;
    if (hold < 2u * O2N_PGATE_KMAX && hold > (uint32_t)want) {
        want = (int32_t)hold;
    }
    const bool twice = present_generates(w, stall_ms, want);
    want = twice ? 1 : want;
    g_sc_intervals.by[want < 4 ? want : 4]++;
    if (want == w->sc_interval) {
        return twice;
    }
    g_sc_intervals.changes++;
    if (told < 8) {
        told++;
        O2N_INFO("NVN: from present %lu on the swapchain's interval is %d, after %d (the game "
                 "asks for %d; gated frames that end here: %u)",
                 LU(w->presents) + 1, want, w->sc_interval, w->shown_interval, hold);
    }
    w->sc_interval = want; /* also if deko3d refuses it, not to ask at each present */
    dkSwapchainSetSwapInterval(w->sc, (uint32_t)want);
    return twice;
}

/* The next swapchain image. Waiting for a free one is the display's pace, so
   calls that may go ahead of queued work are answered in the meantime
   (o2n_nvn_serve_early): a texture set-up on a game thread must not wait for
   the display. After 100 ms deko3d waits by itself. */
static int image_take(NvnQueueHost *q, NvnWinHost *w)
{
    for (uint32_t tries = 200; tries && !o2n_gfx_image_wait(500000); tries--) {
        (void)o2n_nvn_serve_early();
    }
    const int img = dkQueueAcquireImage(q->q, w->sc);
    queue_got_work(q);
    return img;
}

static void image_present(NvnQueueHost *q, NvnWinHost *w, int img)
{
    dkQueuePresentImage(q->q, w->sc, img);
    queue_got_work(q);
}

/* The frame gen diag line's counts and times over its 600 frames. */
static struct {
    uint32_t real, pairs, skip;
    uint64_t acq2_us, pres_gen_us, pres_real_us;
} g_fgd;

static void fg_diag_log(void)
{
    if (g_fgd.real < 600) {
        return;
    }
    extern void o2n_lsfg_diag_pull(uint64_t *, uint64_t *, uint32_t *);
    uint64_t gpu_us = 0, slice_us = 0;
    uint32_t miss_ts = 0;
    o2n_lsfg_diag_pull(&gpu_us, &slice_us, &miss_ts);
    O2N_INFO("NVN: frame gen diag: real=%u pairs=%u gen=%u skip=%u miss_ts=%u "
             "fg_gpu_us=%llu slice_wait_us=%llu acq2_us=%llu pres_gen_us=%llu pres_real_us=%llu "
             "cpu: fg_frame_us=%llu up_us=%llu sub_us=%llu run_us=%llu status_us=%llu",
             g_fgd.real, g_fgd.pairs, g_fgd.pairs, g_fgd.skip, miss_ts, (unsigned long long)gpu_us,
             (unsigned long long)slice_us, (unsigned long long)g_fgd.acq2_us,
             (unsigned long long)g_fgd.pres_gen_us, (unsigned long long)g_fgd.pres_real_us,
             (unsigned long long)g_fgt_all_us, (unsigned long long)g_fgt_up_us,
             (unsigned long long)g_fgt_sub_us, (unsigned long long)g_fgt_run_us,
             (unsigned long long)g_fgt_stat_us);
    g_fgt_all_us = g_fgt_up_us = g_fgt_sub_us = g_fgt_run_us = g_fgt_stat_us = 0;
    memset(&g_fgd, 0, sizeof(g_fgd));
}

/* Frame generation's part of a present: with a generated frame that one is
   presented on *img now, and *img and *screen become the next image, which
   gets the game's frame. False: fg_frame did nothing, the caller goes on as
   without it. */
static bool present_generated(NvnQueueHost *q, NvnWinHost *w, const NvnTexHost *t,
                              const DkImageView *sv, const DkImageRect *sr, int *img,
                              DkImageView *screen)
{
    const DkImageRect all = {0, 0, 0, w->width, w->height, 1};
    const DkImage *gen = NULL;
    const DkImage *hist = fg_frame(q, w, t, sv, sr, &gen);
    DkImageView v;
    g_fgd.real++;
    g_fgd.skip += !hist || !gen;
    if (!hist) {
        return false;
    }
    o2n_fgpace_start(g_nvn.dev);
    if (gen) {
        const uint64_t t_gen = armGetSystemTick();
        dkImageViewDefaults(&v, gen);
        dkCmdBufBlitImage(q->cb, &v, &all, screen, &all, 0, 0);
        o2n_fgpace_picture(q->cb, true);
        ring_submit(q);
        if (g_fg_turns.now == O2N_FG_TURNS_TIMES) {
            o2n_fgpace_time();
        }
        image_present(q, w, *img);
        o2n_fgpace_queued();
        g_fg_pairs++;
        g_fgd.pairs++;
        g_fgd.pres_gen_us += fgt_us(t_gen);
        const uint64_t t_acquire = armGetSystemTick();
        *img = image_take(q, w);
        ring_begin(q);
        dkImageViewDefaults(screen, &w->images[*img]);
        g_fgd.acq2_us += fgt_us(t_acquire);
    }
    const uint64_t t_real = armGetSystemTick();
    dkImageViewDefaults(&v, hist);
    dkCmdBufBlitImage(q->cb, &v, &all, screen, &all, 0, 0);
    o2n_fgpace_picture(q->cb, false);
    g_fgd.pres_real_us += fgt_us(t_real);
    return true;
}

/* Window texture t as the game cropped it, over the whole picture. */
static void present_picture(NvnQueueHost *q, NvnWinHost *w, const NvnTexHost *t, bool fg,
                            bool timed, int *img, DkImageView *screen)
{
    /* Its bytes go to the display as they are, as on the console: read in its
       own sRGB format the 2D engine would decode them on the way and the
       picture would be far too dark. */
    DkImageView sv;
    dkImageViewDefaults(&sv, &t->img);
    sv.format = nvn_window_raw_format(t->format);
    const int32_t *crop = w->shown_crop;
    const bool whole = crop[2] <= 0 || crop[3] <= 0;
    const DkImageRect sr = {crop[0] > 0 ? (uint32_t)crop[0] : 0,
                            crop[1] > 0 ? (uint32_t)crop[1] : 0,
                            0,
                            whole ? t->width : (uint32_t)crop[2],
                            whole ? t->height : (uint32_t)crop[3],
                            1};
    const DkImageRect dr = {0, 0, 0, w->width, w->height, 1};
    mk_present(q, 1);
    /* Never flipped: for a lower-left origin the hardware flips Y while it
       rasterizes (deko3d's OriginLowerLeft), so memory is top down. */
    if (!(fg && present_generated(q, w, t, &sv, &sr, img, screen)) &&
        !present_upscale(q, w, t, &sr, *img)) {
        dkCmdBufBlitImage(q->cb, &sv, &sr, screen, &dr, DkBlitFlag_FilterLinear, 0);
    }
    if (timed) {
        o2n_fgpace_picture(q->cb, false); /* nothing after frame generation's own */
    }
    fg_diag_log();
    mk_present(q, 2);
}

/* The window's crop, logged when the game changes it (8 times). */
static void crop_log(const NvnWinHost *w)
{
    static int32_t last[4];
    static uint32_t told;
    const int32_t *c = w->shown_crop;
    if (told < 8 && memcmp(last, c, sizeof(last))) {
        told++;
        memcpy(last, c, sizeof(last));
        O2N_INFO("NVN: from present %lu the window shows %d,%d %dx%d of its texture",
                 (unsigned long)w->presents + 1, c[0], c[1], c[2], c[3]);
    }
}
