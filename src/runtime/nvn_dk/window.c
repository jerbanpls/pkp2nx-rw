/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* --- windows -------------------------------------------------------------------------
 *
 * A window's swapchain. With docked_output = 1080 its images have the docked
 * size, and a crop shows their top-left 1280x720 while the game last read
 * handheld as the console mode; with 720 they are 1280x720 and need none. */

static bool docked(void)
{
    return o2n_ipc_operation_mode() == 1;
}

/* Brings the picture's size (w->width, w->height: what a present fills) in
   line with the console mode. The swapchain's crop is in the image's memory
   coordinates, as the 2D engine's copy is (deko3d's origin mode concerns
   rasterizing only), so both name the same part of memory; with a lower-left
   origin deko3d flips the window vertically, that part included. */
static void output_follow(NvnWinHost *w, bool first)
{
    if (w->img_w == O2N_OUTPUT_WIDTH && w->img_h == O2N_OUTPUT_HEIGHT) {
        return; /* no room for another size */
    }
    const bool big = docked();
    const uint32_t width = big ? w->img_w : O2N_OUTPUT_WIDTH, height = big ? w->img_h : O2N_OUTPUT_HEIGHT;
    if (first || w->width != width || w->height != height) {
        static uint32_t told;
        dkSwapchainSetCrop(w->sc, 0, 0, (int32_t)width, (int32_t)height);
        w->width = width;
        w->height = height;
        if (told++ < 16) {
            O2N_INFO("NVN: from present %lu on the picture has %ux%u (%s), cut out of images of "
                     "%ux%u",
                     (unsigned long)w->presents + 1, width, height, big ? "docked" : "handheld",
                     w->img_w, w->img_h);
        }
    }
}

/* A swapchain of the first n images, NULL when it is refused. deko3d tells
   of a refusal (nwindowSetDimensions, nwindowConfigureBuffer) with
   diagAbortWithResult and not with NULL, so the try has a guard of its own:
   the one around the service call would fail the window before fewer images
   were tried. deko3d takes the half-made swapchain down first, which gives
   the window's buffers back, so another try can follow. */
static DkSwapchain swapchain_try(void *nwin, const DkImage *const *images, uint32_t n)
{
    DkSwapchainMaker maker;
    dkSwapchainMakerDefaults(&maker, g_nvn.dev, nwin, images, n);
    NvnGuard g;
    if (GUARD_TRY(&g)) {
        guard_log("dkSwapchainCreate");
        return NULL;
    }
    DkSwapchain made = dkSwapchainCreate(&maker);
    GUARD_END(&g);
    return made;
}

/* The layout of a 2D image of RGBA8 texels. pitch: the bytes of a row if the
   image is pitch-linear, else 0. */
static void rgba_layout(DkImageLayout *layout, uint32_t flags, uint32_t w, uint32_t h,
                        uint32_t pitch)
{
    DkImageLayoutMaker maker;
    dkImageLayoutMakerDefaults(&maker, g_nvn.dev);
    maker.format = DkImageFormat_RGBA8_Unorm;
    maker.dimensions[1] = h;
    maker.dimensions[0] = w;
    maker.flags = flags;
    if (pitch) {
        maker.pitchStride = pitch;
    }
    dkImageLayoutInitialize(layout, &maker);
}

/* The block and images of a swapchain for window w: `room` of them, their
   addresses in list. False: no memory. */
static bool win_images_make(NvnWinHost *w, uint32_t room, const DkImage *list[NVN_SC_IMAGES_MAX])
{
    DkImageLayout layout;
    rgba_layout(&layout,
                DkImageFlags_Usage2DEngine | DkImageFlags_UsagePresent | DkImageFlags_UsageRender,
                w->img_w, w->img_h, 0);
    const uint32_t align = dkImageLayoutGetAlignment(&layout);
    const uint32_t each = ((uint32_t)dkImageLayoutGetSize(&layout) + align - 1) & ~(align - 1);
    const DkMemBlockMaker block =
        block_maker(room * each, DkMemBlockFlags_Image | DkMemBlockFlags_GpuCached);
    w->mem = memblock_create(&block);
    for (uint32_t i = 0; w->mem && i < room; i++) {
        dkImageInitialize(&w->images[i], &layout, w->mem, i * each);
        list[i] = &w->images[i];
    }
    return w->mem != NULL;
}

/* A swapchain with w->nimg of the images, or with fewer when the system
   refuses that: first the game's own number (asked), then 2. w->nimg tells
   what it became. */
static DkSwapchain win_swapchain(NvnWinHost *w, void *nwin, const DkImage *const *list,
                                 uint32_t asked)
{
    bool option = w->nimg != asked; /* gpu_swapchain_images named the number */
    for (;;) {
        const DkSwapchain made = swapchain_try(nwin, list, w->nimg);
        const uint32_t next = option ? asked : 2;
        if (made || (!option && w->nimg <= 2)) {
            return made;
        }
        O2N_ERR("NVN: %sno swapchain with %u images; next try: %u",
                option ? "gpu_swapchain_images: " : "", w->nimg, next);
        w->nimg = next;
        option = false;
    }
}

/* The swapchain of window slot: 0, or k_fail. */
static uint32_t win_init(uint32_t slot)
{
    if (!device_ready()) {
        return k_fail;
    }
    NvnWinHost *const w = &g_nvn.wins[slot - 1];
    void *const nwin = o2n_gfx_take_window();
    if (!nwin) {
        O2N_ERR("NVN: the launcher has no window to give the game's swapchain");
        return k_fail;
    }
    const bool full = g_o2n_gfx.docked_output != 720;
    w->img_w = full ? O2N_OUTPUT_DOCKED_WIDTH : O2N_OUTPUT_WIDTH;
    w->img_h = full ? O2N_OUTPUT_DOCKED_HEIGHT : O2N_OUTPUT_HEIGHT;

    /* The game's own number of window textures, 2 or 3, unless
       gpu_swapchain_images names another. The memory has room for the game's
       number as well, for when the system refuses the other one. */
    const uint32_t asked = w->ntex <= 2 ? 2 : 3;
    const DkImage *list[NVN_SC_IMAGES_MAX];
    w->nimg = g_sc_images ? g_sc_images : asked;
    if (!win_images_make(w, w->nimg > asked ? w->nimg : asked, list)) {
        O2N_ERR("NVN: there is no memory for the swapchain's images");
        return k_fail;
    }
    w->sc = win_swapchain(w, nwin, list, asked);
    if (!w->sc) {
        block_free(&w->mem);
        O2N_ERR("NVN: deko3d made no swapchain, so the window stays without one");
        return k_fail;
    }
    w->sc_interval = w->interval > 0 ? w->interval : 1;
    dkSwapchainSetSwapInterval(w->sc, (uint32_t)w->sc_interval);
    /* Nothing is shown yet. */
    memset(w->shown_crop, 0, sizeof(w->shown_crop));
    w->shown_interval = w->interval;
    w->width = O2N_OUTPUT_WIDTH;
    w->height = O2N_OUTPUT_HEIGHT;
    O2N_INFO("NVN: window %u has a swapchain of %u images of %ux%u (the docked output's size) for "
             "the game's %d texture(s), at interval %d",
             slot, w->nimg, w->img_w, w->img_h, w->ntex, w->interval);
    output_follow(w, true);
    return 0;
}

static uint32_t win_fini(uint32_t slot)
{
    NvnWinHost *const w = &g_nvn.wins[slot - 1];
    /* Any queue may still draw into the images. */
    for (NvnQueueHost *q = g_nvn.queues; q < g_nvn.queues + NVN_MAX_QUEUES; q++) {
        if (q->q) {
            dkQueueWaitIdle(q->q);
        }
    }
    if (w->sc) {
        dkSwapchainDestroy(w->sc);
    }
    if (w->mem) {
        dkMemBlockDestroy(w->mem);
    }
    w->sc = NULL;
    w->mem = NULL;
    O2N_INFO("NVN: window %u is closed; it had %lu presents", slot, LU(w->presents));
    __atomic_store_n(&w->used, 0, __ATOMIC_RELEASE); /* the slot is free */
    return 0;
}

/* --- present probe: what the screen shows -------------------------------------------
 *
 * Tells a game that draws black from a copy that fails: some presents copy a
 * few texels to blocks the CPU reads, and a later present logs them once the
 * GPU is past them. In g_probe: five points and one texel of the status strip
 * from the swapchain image, as it goes to the display (RGBA8), then the
 * centre texel of the game's window texture (its raw bytes). In g_probe_grid:
 * a grid of the window texture's texels, since a loading screen can be black
 * but for a small icon. A texel that still has the filling was not copied. */
#define PROBE_POINTS 5u
enum { PROBE_STRIP = PROBE_POINTS, PROBE_TEX, PROBE_COPIES };
#define PROBE_STRIDE 0x100u /* one copy destination each */
#define PROBE_BLOCK 0x1000u
_Static_assert(PROBE_COPIES * PROBE_STRIDE <= PROBE_BLOCK, "probe block");
enum { GRID_W = 32, GRID_H = 18, GRID_STRIDE = 16 }; /* texels, and bytes for each */
#define GRID_SIZE ((GRID_W * GRID_H * GRID_STRIDE + 0xFFFu) & ~0xFFFu)
#define PROBE_FILL 0xEE
static DkMemBlock g_probe, g_probe_grid;
static DkFence g_probe_fence;
static bool g_probe_armed, g_probe_grid_armed, g_probe_failed;
/* Of the armed probe: */
static uint32_t g_probe_tslot, g_probe_format;
static uint64_t g_probe_present;

static bool pass_frame(uint64_t after_present);

/* The first presents, one a second in, then one about every 10 s; and those
   of the frames with pass summaries. */
static bool probe_due(uint64_t n)
{
    return n <= 3 || n == 60 || n % 600 == 0 || pass_frame(n - 1);
}

/* The first three bytes of a texel, added up: R, G and B of RGBA8. */
static uint32_t texel_sum(uint32_t v)
{
    return (v & 0xFF) + (v >> 8 & 0xFF) + (v >> 16 & 0xFF);
}

static void probe_grid_log(void)
{
    const volatile uint32_t *g = dkMemBlockGetCpuAddr(g_probe_grid);
    uint32_t lit = 0, missing = 0, best = 0;
    uint32_t left = GRID_W, right = 0, upper = GRID_H, lower = 0;
    for (uint32_t i = 0; i < GRID_W * GRID_H; i++, g += GRID_STRIDE / sizeof(*g)) {
        const uint32_t v = *g, x = i % GRID_W, y = i / GRID_W;
        if (v == PROBE_FILL * 0x01010101u) {
            missing++;
        } else if (texel_sum(v)) {
            lit++;
            left = x < left ? x : left;
            right = x > right ? x : right;
            upper = y < upper ? y : upper;
            lower = y; /* rows only go up */
            best = texel_sum(v) > texel_sum(best) ? v : best;
        }
    }
    if (!lit) {
        O2N_INFO("NVN: present %lu: the game picture is black at all %u grid samples%s",
                 (unsigned long)g_probe_present, GRID_W * GRID_H - missing,
                 missing ? " (the rest were not copied)" : "");
        return;
    }
    O2N_INFO("NVN: present %lu: the game picture has %u of %u grid samples not black (columns "
             "%u-%u, rows %u-%u of %ux%u; brightest %08x)%s",
             (unsigned long)g_probe_present, lit, GRID_W * GRID_H, left, right, upper, lower,
             GRID_W, GRID_H, best, missing ? "; some samples not copied" : "");
}

/* Word i of what the probe copied to its place `spot`. */
static uint32_t probe_word(const volatile uint8_t *block, uint32_t spot, uint32_t i)
{
    return ((const volatile uint32_t *)(const volatile void *)&block[PROBE_STRIDE * spot])[i];
}

/* Logs an earlier present's probe once the GPU has written it. */
static void probe_read(void)
{
    if (!g_probe_armed || dkFenceWait(&g_probe_fence, 0) != DkResult_Success) {
        return;
    }
    const volatile uint8_t *const b = dkMemBlockGetCpuAddr(g_probe);
    _Static_assert(PROBE_POINTS == 5, "the centre and four points");
    O2N_INFO_LONG("NVN: present %lu on the screen, as 0xAABBGGRR: %08x in the centre, %08x %08x "
                  "%08x %08x at the quarter points, %08x in the status strip. The game's texture "
                  "(slot %u, format 0x%x) has %08x %08x in its centre",
                  LU(g_probe_present), probe_word(b, 0, 0), probe_word(b, 1, 0),
                  probe_word(b, 2, 0), probe_word(b, 3, 0), probe_word(b, 4, 0),
                  probe_word(b, PROBE_STRIP, 0), g_probe_tslot, g_probe_format,
                  /* its bytes in the order of memory */
                  __builtin_bswap32(probe_word(b, PROBE_TEX, 0)),
                  __builtin_bswap32(probe_word(b, PROBE_TEX, 1)));
    if (g_probe_grid_armed) {
        probe_grid_log();
    }
    g_probe_armed = g_probe_grid_armed = false;
}

static void texel_copy(DkCmdBuf cb, const DkImageView *v, uint32_t x, uint32_t y, DkGpuAddr to)
{
    const DkImageRect r = {x, y, 0, 1, 1, 1};
    const DkCopyBuf d = {to, 0, 0};
    dkCmdBufCopyImageToBuffer(cb, v, &r, &d, 0);
}

/* A block for the CPU to read copies from (CPU uncached, GPU cached). */
static DkMemBlock probe_block(uint32_t size)
{
    DkMemBlockMaker mm;
    dkMemBlockMakerDefaults(&mm, g_nvn.dev, size);
    return memblock_create(&mm);
}

/* The copies from the picture on the screen: the points, in quarters of its
   size, and one from the status strip. */
static void probe_screen(DkCmdBuf cb, const DkImageView *screen, uint32_t w, uint32_t h,
                         uint32_t strip_y, DkGpuAddr to)
{
    static const uint8_t k_quarters[PROBE_POINTS][2] = {
        {2, 2}, /* the centre */
        {1, 1}, {3, 1}, {1, 3}, {3, 3},
    };
    for (uint32_t i = 0; i < PROBE_POINTS; i++) {
        texel_copy(cb, screen, k_quarters[i][0] * w / 4, k_quarters[i][1] * h / 4,
                   to + i * PROBE_STRIDE);
    }
    texel_copy(cb, screen, 4, strip_y < h ? strip_y : h - 1, to + PROBE_STRIP * PROBE_STRIDE);
}

/* The copies from the game's window texture: its centre, and the middles of
   the grid's cells if the grid has memory. */
static void probe_texture(DkCmdBuf cb, const NvnTexHost *t, DkGpuAddr to)
{
    DkImageView v;
    dkImageViewDefaults(&v, &t->img);
    texel_copy(cb, &v, t->width / 2, t->height / 2, to + PROBE_TEX * PROBE_STRIDE);
    g_probe_grid = g_probe_grid ? g_probe_grid : probe_block(GRID_SIZE);
    if (!g_probe_grid) {
        return;
    }
    memset(dkMemBlockGetCpuAddr(g_probe_grid), PROBE_FILL, GRID_SIZE);
    DkGpuAddr cell = dkMemBlockGetGpuAddr(g_probe_grid);
    for (uint32_t row = 0; row < GRID_H; row++) {
        for (uint32_t col = 0; col < GRID_W; col++, cell += GRID_STRIDE) {
            texel_copy(cb, &v, (2 * col + 1) * t->width / (2 * GRID_W),
                       (2 * row + 1) * t->height / (2 * GRID_H), cell);
        }
    }
    g_probe_grid_armed = true;
}

/* The probe of present n, in q's commands after the picture's copy. strip_y:
   a row of the status strip, whose texel has the strip's background once its
   copy landed (without a strip it has the game's picture). t: the window
   texture, NULL when it has no image. */
static void probe_record(NvnQueueHost *q, const DkImageView *screen, uint32_t w, uint32_t h,
                         uint32_t strip_y, const NvnTexHost *t, uint32_t tslot, uint64_t n)
{
    if (g_probe_failed || g_probe_armed || !probe_due(n)) {
        return;
    }
    g_probe = g_probe ? g_probe : probe_block(PROBE_BLOCK);
    if (!g_probe) {
        g_probe_failed = true;
        ONCE("NVN: present probe is off: it got no memory");
        return;
    }
    memset(dkMemBlockGetCpuAddr(g_probe), PROBE_FILL, PROBE_COPIES * PROBE_STRIDE);
    const DkGpuAddr to = dkMemBlockGetGpuAddr(g_probe);
    dkCmdBufBarrier(q->cb, DkBarrier_Full, 0); /* the picture's copy comes first */
    probe_screen(q->cb, screen, w, h, strip_y, to);
    if (t && t->ok && t->width && t->height) {
        probe_texture(q->cb, t, to);
    }
    dkCmdBufSignalFence(q->cb, &g_probe_fence, true);
    g_probe_tslot = tslot;
    g_probe_format = t ? t->format : 0;
    g_probe_present = n;
    g_probe_armed = true;
}

/* --- screen dump (diagnostic) ----------------------------------------------------
 *
 * Saves the window texture of a present as screen-<k>.bmp, next to the logs.
 * The file has three panes under each other, SHOT_W x SHOT_PANE each: the
 * whole picture made smaller, then a cut at full size from the area where
 * menus usually are (starting at 1/5 of the width, 1/4 of the height), then
 * the top-left corner at full size. The 2D engine fills a pitch-linear image
 * with them, from which the CPU makes a 24-bit BMP. When: present 600 gives
 * file 1; 301, 1201 and 2401 presents after the first image registration give
 * 2, 3 and 4 (the frame capture and the readback use the same frames); files
 * from 5 on come with the periodic diagnostic frames (diag_index). The log
 * says which cuts were made, and what crop the window has. */
#define SHOT_PANES 3u
#define SHOT_PANE 360u
#define SHOT_W 640u
#define SHOT_H (SHOT_PANES * SHOT_PANE)
#define SHOT_ROW (SHOT_W * 3u) /* a row in the file; a multiple of 4, as BMP wants */
_Static_assert(SHOT_ROW % 4 == 0, "BMP rows");
#define LE16(v) (v) & 0xFF, (v) >> 8 & 0xFF
#define LE32(v) LE16(v), LE16((v) >> 16)
#define SHOT_HDR 54u
#define SHOT_FILE (SHOT_HDR + SHOT_ROW * SHOT_H)
/* The file's head, the same for each: a BITMAPFILEHEADER and a
   BITMAPINFOHEADER (40 bytes). */
static const uint8_t k_shot_hdr[SHOT_HDR] = {
    'B', 'M', LE32(SHOT_FILE), LE32(0), LE32(SHOT_HDR), /* where the pixels start */
    LE32(40), LE32(SHOT_W), LE32(SHOT_H), LE16(1), LE16(24), /* planes, bits a pixel */
    LE32(0), LE32(SHOT_ROW * SHOT_H), /* not packed; the pixels' bytes */
};
#undef LE16
#undef LE32
static struct {
    /* The picture, */
    DkImage img;
    DkMemBlock mem;
    DkFence fence;
    bool made, failed;
    /* and what is in it from being armed to the file's end: */
    bool armed;
    uint32_t file, tslot, tw, th;
    uint64_t present;
    int32_t crop[4];
    DkImageRect pane[SHOT_PANES]; /* what each pane shows of the texture */
} g_shot;
/* The file is written by the launcher main thread (o2n/diagfile.h), which
   reads g_shot.mem as it goes: nothing new is copied there while it is busy. */
static size_t shot_fill(O2nDiagFile *d, uint64_t at, uint8_t *buf, size_t max);
static void shot_done(O2nDiagFile *d, bool ok);
static O2nDiagFile g_shot_df = {.size = SHOT_FILE, .fill = shot_fill, .done = shot_done};
static uint8_t g_shot_line[SHOT_ROW];
static const volatile uint32_t *g_shot_cpu;

/* The file present n goes to, counted from 0; -1: none. */
static int shot_due(uint64_t n)
{
    if (g_o2n_gfx.diagnostics && n == 600) {
        return 0;
    }
    if (!g_o2n_gfx.diagnostics || !g_pass_first || n < g_pass_first) {
        return -1;
    }
    switch (n - g_pass_first) {
    case 301:
        return 1;
    case 1201:
        return 2;
    case 2401:
        return 3;
    default: {
        const uint32_t k = diag_index(n - 1);
        return k ? 3 + (int)k : -1;
    }
    }
}

/* Up to max bytes of the file from byte at on: the header, then the rows
   from the bottom up as B, G, R. Runs on the launcher main thread. */
static size_t shot_fill(O2nDiagFile *d, uint64_t at, uint8_t *buf, size_t max)
{
    (void)d;
    if (at < sizeof(k_shot_hdr)) {
        const size_t left = sizeof(k_shot_hdr) - (size_t)at, n = left < max ? left : max;
        memcpy(buf, k_shot_hdr + at, n);
        return n;
    }
    at -= sizeof(k_shot_hdr);
    size_t done = 0;
    while (done < max && at < (uint64_t)SHOT_ROW * SHOT_H) {
        const uint32_t row = (uint32_t)(at / SHOT_ROW), skip = (uint32_t)(at % SHOT_ROW);
        size_t n = SHOT_ROW - skip;
        n = n < max - done ? n : max - done;
        /* A whole row goes straight into buf, a part of one by way of
           g_shot_line. */
        uint8_t *out = n == SHOT_ROW ? buf + done : g_shot_line;
        const volatile uint32_t *px = g_shot_cpu + (size_t)(SHOT_H - 1 - row) * SHOT_W;
        for (uint32_t x = 0; x < SHOT_W; x++) {
            const uint32_t v = px[x];
            out[3 * x + 0] = (uint8_t)(v >> 16);
            out[3 * x + 1] = (uint8_t)(v >> 8);
            out[3 * x + 2] = (uint8_t)v;
        }
        if (out == g_shot_line) {
            memcpy(buf + done, g_shot_line + skip, n);
        }
        done += n;
        at += n;
    }
    return done;
}

static void shot_done(O2nDiagFile *d, bool ok)
{
    (void)d;
    const DkImageRect *const mid = &g_shot.pane[1], *const corner = &g_shot.pane[2];
    const int32_t *const crop = g_shot.crop;
    O2N_INFO("NVN: screen-%u.bmp %s: present %lu from window texture slot %u (%ux%u, cropped by "
             "the window to %d,%d %dx%d) in %ux%u: scaled, then 1:1 from %u,%u and from %u,%u",
             g_shot.file + 1, ok ? "is written" : "could not be written", LU(g_shot.present),
             g_shot.tslot, g_shot.tw, g_shot.th, crop[0], crop[1], crop[2], crop[3], SHOT_W,
             SHOT_H, mid->x, mid->y, corner->x, corner->y);
}

/* Hands the file over once the GPU has made the picture. */
static void shot_write(void)
{
    const bool made = g_shot.armed && dkFenceWait(&g_shot.fence, 0) == DkResult_Success;
    if (!made) {
        return;
    }
    char *const path = g_shot_df.path;
    g_shot_cpu = dkMemBlockGetCpuAddr(g_shot.mem);
    g_shot.armed = false;
    o2n_snprintf(path, sizeof(g_shot_df.path), "%s/screen-%u.bmp", o2n_log_dir(), g_shot.file + 1);
    if (!o2n_diagfile_post(&g_shot_df)) {
        O2N_ERR("NVN: screen dump: no %s this time, as too many diagnostic files wait to be "
                "written", path);
    }
}

/* The image the panes are copied into. */
static bool shot_make(void)
{
    DkImageLayout layout;
    rgba_layout(&layout, DkImageFlags_Usage2DEngine | DkImageFlags_PitchLinear, SHOT_W, SHOT_H,
                SHOT_W * 4u);
    const DkMemBlockMaker block = block_maker(
        (uint32_t)dkImageLayoutGetSize(&layout),
        DkMemBlockFlags_Image | DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    g_shot.mem = memblock_create(&block);
    if (g_shot.mem) {
        dkImageInitialize(&g_shot.img, &layout, g_shot.mem, 0);
    }
    return g_shot.mem != NULL;
}

/* The start of a crop of n texels that wants to begin at `at` of `size`. */
static uint32_t crop_start(uint32_t at, uint32_t n, uint32_t size)
{
    return at + n <= size ? at : size - n;
}

/* Has the dump its image? Asked for once a run. */
static bool shot_ready(void)
{
    if (!g_shot.made) {
        g_shot.made = true;
        g_shot.failed = !shot_make();
        if (g_shot.failed) {
            ONCE("NVN: screen dump is off: it got no memory");
        }
    }
    return !g_shot.failed;
}

/* The panes of texture t: all of it scaled, then two cuts 1:1, from its
   middle and from its corner. */
static void shot_copy(DkCmdBuf cb, const NvnTexHost *t)
{
    const uint32_t cw = t->width < SHOT_W ? t->width : SHOT_W;
    const uint32_t ch = t->height < SHOT_PANE ? t->height : SHOT_PANE;
    const struct {
        DkImageRect from;
        uint32_t w, h, flags;
    } pane[SHOT_PANES] = {
        {{0, 0, 0, t->width, t->height, 1}, SHOT_W, SHOT_PANE, DkBlitFlag_FilterLinear},
        {{crop_start(t->width / 5, cw, t->width), crop_start(t->height / 4, ch, t->height), 0, cw,
          ch, 1}, cw, ch, 0},
        {{0, 0, 0, cw, ch, 1}, cw, ch, 0},
    };
    DkImageView from, to;
    dkImageViewDefaults(&from, &t->img);
    from.format = nvn_window_raw_format(t->format); /* as the present copies it */
    dkImageViewDefaults(&to, &g_shot.img);
    /* After the picture's copy; the panes do not overlap. */
    dkCmdBufBarrier(cb, DkBarrier_Full, 0);
    for (uint32_t i = 0; i < SHOT_PANES; i++) {
        const DkImageRect at = {0, i * SHOT_PANE, 0, pane[i].w, pane[i].h, 1};
        g_shot.pane[i] = pane[i].from;
        dkCmdBufBlitImage(cb, &from, &g_shot.pane[i], &to, &at, pane[i].flags, 0);
    }
}

/* The dump of present n, in q's commands after the picture's copy. */
static void shot_record(NvnQueueHost *q, const NvnWinHost *w, const NvnTexHost *t, uint32_t tslot,
                        uint64_t n)
{
    const int file = shot_due(n);
    const bool free_now = !g_shot.armed && !g_shot.failed;
    if (file < 0 || !free_now || !t || !t->ok || !t->width || !t->height) {
        return;
    }
    if (o2n_diagfile_busy(&g_shot_df)) {
        ONCE("NVN: screen dump: the file before is still being written, so one is left out");
        return;
    }
    if (!shot_ready()) {
        return;
    }
    shot_copy(q->cb, t);
    dkCmdBufSignalFence(q->cb, &g_shot.fence, true);
    /* For the file's log line. */
    memcpy(g_shot.crop, w->shown_crop, sizeof(g_shot.crop));
    g_shot.present = n;
    g_shot.file = (uint32_t)file;
    g_shot.tslot = tslot;
    g_shot.tw = t->width;
    g_shot.th = t->height;
    g_shot.armed = true;
}
