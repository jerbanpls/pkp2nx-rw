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
    return o2n_ipc_docked();
}

/* Brings the picture's size (w->width, w->height: what a present fills; 0 at
   first) in line with the console mode. The swapchain's crop is in the image's
   memory coordinates, as the 2D engine's copy is (deko3d's origin mode
   concerns rasterizing only), so both name the same part of memory; with a
   lower-left origin deko3d flips the window vertically, that part included. */
static void picture_follow(NvnWinHost *w)
{
    const bool cropped = w->img_w > O2N_OUTPUT_WIDTH; /* else there is one size, all of the image */
    const bool big = cropped && docked();
    const Size2 size = {big ? w->img_w : O2N_OUTPUT_WIDTH, big ? w->img_h : O2N_OUTPUT_HEIGHT};
    if (w->width == size.w && w->height == size.h) {
        return;
    }
    w->width = size.w;
    w->height = size.h;
    if (!cropped) {
        return;
    }
    dkSwapchainSetCrop(w->sc, 0, 0, (int32_t)size.w, (int32_t)size.h);
    static uint32_t told;
    if (told++ < 16) {
        O2N_INFO("NVN: from present %lu on the picture has %ux%u (%s), cut out of images of "
                 "%ux%u",
                 (unsigned long)w->presents + 1, size.w, size.h, big ? "docked" : "handheld",
                 w->img_w, w->img_h);
    }
}

/* A swapchain of the first n images, NULL when it is refused. deko3d tells
   of a refusal (nwindowSetDimensions, nwindowConfigureBuffer) with
   diagAbortWithResult and not with NULL, so the try has a guard of its own:
   the one around the service call would fail the window before fewer images
   were tried. deko3d takes the half-made swapchain down first, which gives
   the window's buffers back, so another try can follow. */
typedef struct {
    DkSwapchainMaker maker;
    DkSwapchain made;
} SwapchainJob;

static void swapchain_job(void *ctx)
{
    SwapchainJob *const j = ctx;
    j->made = dkSwapchainCreate(&j->maker);
}

static DkSwapchain swapchain_try(void *nwin, const DkImage *const *images, uint32_t n)
{
    SwapchainJob job = {.made = NULL};
    dkSwapchainMakerDefaults(&job.maker, g_nvn.dev, nwin, images, n);
    return guarded("dkSwapchainCreate", swapchain_job, &job) ? job.made : NULL;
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

/* The images of window w and their swapchain. NULL, or what went wrong. */
static const char *win_open(NvnWinHost *w)
{
    void *const nwin = o2n_gfx_take_window();
    if (!nwin) {
        return "the launcher has no window to give the game's swapchain";
    }
    const bool full = g_o2n_gfx.docked_output != 720;
    w->img_w = full ? O2N_OUTPUT_DOCKED_WIDTH : O2N_OUTPUT_WIDTH;
    w->img_h = full ? O2N_OUTPUT_DOCKED_HEIGHT : O2N_OUTPUT_HEIGHT;

    /* The game's own number of window textures, 2 or 3, unless
       gpu_swapchain_images names another. The memory has room for the game's
       number as well, for when the system refuses the other one. */
    const uint32_t asked = w->ntex <= 2 ? 2 : 3;
    const DkImage *list[NVN_SC_IMAGES_MAX];
    w->nimg = swapchain_images(asked);
    if (!win_images_make(w, w->nimg > asked ? w->nimg : asked, list)) {
        return "there is no memory for the swapchain's images";
    }
    w->sc = win_swapchain(w, nwin, list, asked);
    if (!w->sc) {
        block_free(&w->mem);
        return "deko3d made no swapchain, so the window stays without one";
    }
    return NULL;
}

/* The swapchain of window slot: 0, or k_fail. */
static uint32_t win_init(uint32_t slot)
{
    if (!device_ready()) {
        return k_fail;
    }
    NvnWinHost *const w = &g_nvn.wins[slot - 1];
    const char *const wrong = win_open(w);
    if (wrong) {
        O2N_ERR("NVN: %s", wrong);
        return k_fail;
    }
    /* Never 0, which would tear. The game's own number stays as it is. */
    w->sc_interval = w->interval > 1 ? w->interval : 1;
    dkSwapchainSetSwapInterval(w->sc, (uint32_t)w->sc_interval);
    /* Nothing is shown yet. */
    memset(w->shown_crop, 0, sizeof(w->shown_crop));
    w->shown_interval = w->interval;
    w->width = w->height = 0;
    O2N_INFO("NVN: window %u has a swapchain of %u images of %ux%u (the docked output's size) for "
             "the game's %d texture(s), at interval %d",
             slot, w->nimg, w->img_w, w->img_h, w->ntex, w->interval);
    picture_follow(w);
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
    const DkSwapchain sc = w->sc;
    w->sc = NULL;
    if (sc) {
        dkSwapchainDestroy(sc);
    }
    block_free(&w->mem); /* only now: the swapchain names its images */
    O2N_INFO("NVN: window %u is closed; it had %lu presents", slot, LU(w->presents));
    __atomic_store_n(&w->used, 0, __ATOMIC_RELEASE);
    return 0;
}

/* Texels on their way from the GPU to the CPU, one copy at a time. */
typedef struct {
    DkFence fence;
    bool under_way; /* from readback_send until readback_landed says yes */
} Readback;

/* After the commands that copy them. */
static void readback_send(DkCmdBuf cb, Readback *r)
{
    dkCmdBufSignalFence(cb, &r->fence, true);
    r->under_way = true;
}

/* True once for each: the GPU has written them. */
static bool readback_landed(Readback *r)
{
    if (r->under_way && dkFenceWait(&r->fence, 0) == DkResult_Success) {
        r->under_way = false;
        return true;
    }
    return false;
}

/* --- present probe: what the screen shows -------------------------------------------
 *
 * Tells a game that draws black from a copy that fails: some presents copy a
 * few texels to blocks the CPU reads, and a later present logs them once the
 * GPU is past them. In g_probe.spots: five points and one texel of the status
 * strip from the swapchain image, as it goes to the display (RGBA8), then the
 * centre texel of the game's window texture (its raw bytes). In g_probe.grid:
 * a grid of the window texture's texels, since a loading screen can be black
 * but for a small icon. A texel that still has the filling was not copied. */
#define PROBE_POINTS 5u
enum { PROBE_STRIP = PROBE_POINTS, PROBE_TEX, PROBE_COPIES };
/* A copy's place in spots: deko3d wants it aligned, and it is no other's cache
   line. */
typedef struct {
    _Alignas(256) uint32_t texel[64];
} ProbeSpot;
#define PROBE_BLOCK 0x1000u
_Static_assert(PROBE_COPIES * sizeof(ProbeSpot) <= PROBE_BLOCK, "probe block");
enum { GRID_W = 32, GRID_H = 18, GRID_STRIDE = 16 }; /* texels, and bytes for each */
enum { GRID_BLOCK = (GRID_W * GRID_H * GRID_STRIDE + 0xFFF) / 0x1000 * 0x1000 };
#define PROBE_FILL 0xEE
static struct {
    DkMemBlock spots, grid;
    bool failed; /* no memory for spots: off for the run */
    /* One probe at a time, until it is read: */
    Readback copy;
    bool with_grid;
    uint32_t tslot, format; /* the window texture */
    uint64_t present;
} g_probe;

/* Device reset. */
static void probe_fini(void)
{
    block_free(&g_probe.spots);
    block_free(&g_probe.grid);
    g_probe.failed = g_probe.copy.under_way = false;
}

/* The first presents, one a second in, then one about every 10 s; and those
   of the frames with pass summaries. */
static bool probe_due(uint64_t n)
{
    const bool by_number = n < 4 || n == 60 || n % 600 == 0;
    return by_number || diag_plan(n - 1).summary;
}

/* The first three bytes of a texel, added up: R, G and B of RGBA8. */
static uint32_t texel_sum(uint32_t v)
{
    return (v & 0xFF) + (v >> 8 & 0xFF) + (v >> 16 & 0xFF);
}

static void probe_grid_log(void)
{
    const volatile uint32_t *g = dkMemBlockGetCpuAddr(g_probe.grid);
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
        O2N_INFO("NVN: present %lu: the game picture is black at all %u grid samples read%s",
                 LU(g_probe.present), GRID_W * GRID_H - missing,
                 missing ? " (the rest were not copied)" : "");
        return;
    }
    O2N_INFO("NVN: present %lu: the game picture has %u of %u grid samples not black "
             "(columns %u-%u, rows %u-%u of %ux%u; brightest %08x)%s",
             LU(g_probe.present), lit, GRID_W * GRID_H, left, right, upper, lower,
             GRID_W, GRID_H, best, missing ? "; some samples not copied" : "");
}

/* Logs an earlier present's probe once the GPU has written it. */
static void probe_read(void)
{
    if (!readback_landed(&g_probe.copy)) {
        return;
    }
    const volatile ProbeSpot *const s = dkMemBlockGetCpuAddr(g_probe.spots);
    _Static_assert(PROBE_POINTS == 5, "the centre and four points");
    O2N_INFO_LONG("NVN: present %lu on the screen, as 0xAABBGGRR: %08x in the centre, %08x %08x "
                  "%08x %08x at the quarter points, %08x in the status strip. The game's texture "
                  "(slot %u, format 0x%x) has %08x %08x in its centre",
                  LU(g_probe.present), s[0].texel[0], s[1].texel[0], s[2].texel[0], s[3].texel[0],
                  s[4].texel[0], s[PROBE_STRIP].texel[0], g_probe.tslot, g_probe.format,
                  /* its bytes in the order of memory */
                  __builtin_bswap32(s[PROBE_TEX].texel[0]),
                  __builtin_bswap32(s[PROBE_TEX].texel[1]));
    if (g_probe.with_grid) {
        probe_grid_log();
    }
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
    const DkMemBlockMaker mm = block_maker(size, MEM_COMMON);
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
                   to + i * sizeof(ProbeSpot));
    }
    texel_copy(cb, screen, 4, strip_y < h ? strip_y : h - 1, to + PROBE_STRIP * sizeof(ProbeSpot));
}

/* The copies from the game's window texture: its centre, and the middles of
   the grid's cells if the grid has memory: true then. */
static bool probe_texture(DkCmdBuf cb, const NvnTexHost *t, DkGpuAddr to)
{
    DkImageView v;
    dkImageViewDefaults(&v, &t->img);
    texel_copy(cb, &v, t->width / 2, t->height / 2, to + PROBE_TEX * sizeof(ProbeSpot));
    g_probe.grid = g_probe.grid ? g_probe.grid : probe_block(GRID_BLOCK);
    if (!g_probe.grid) {
        return false;
    }
    memset(dkMemBlockGetCpuAddr(g_probe.grid), PROBE_FILL, GRID_BLOCK);
    DkGpuAddr cell = dkMemBlockGetGpuAddr(g_probe.grid);
    for (uint32_t row = 0; row < GRID_H; row++) {
        for (uint32_t col = 0; col < GRID_W; col++, cell += GRID_STRIDE) {
            texel_copy(cb, &v, (2 * col + 1) * t->width / (2 * GRID_W),
                       (2 * row + 1) * t->height / (2 * GRID_H), cell);
        }
    }
    return true;
}

/* The probe of present n, in q's commands after the picture's copy. strip_y:
   a row of the status strip, whose texel has the strip's background once its
   copy landed (without a strip it has the game's picture). t: the window
   texture, NULL when it has no image. */
static void probe_record(NvnQueueHost *q, const DkImageView *screen, uint32_t w, uint32_t h,
                         uint32_t strip_y, const NvnTexHost *t, uint32_t tslot, uint64_t n)
{
    if (g_probe.failed || g_probe.copy.under_way || !probe_due(n)) {
        return;
    }
    g_probe.spots = g_probe.spots ? g_probe.spots : probe_block(PROBE_BLOCK);
    g_probe.failed = !g_probe.spots;
    if (g_probe.failed) {
        ONCE("NVN: present probe is off: it got no memory");
        return;
    }
    memset(dkMemBlockGetCpuAddr(g_probe.spots), PROBE_FILL, PROBE_COPIES * sizeof(ProbeSpot));
    const DkGpuAddr to = dkMemBlockGetGpuAddr(g_probe.spots);
    dkCmdBufBarrier(q->cb, DkBarrier_Full, 0); /* the picture's copy comes first */
    probe_screen(q->cb, screen, w, h, strip_y, to);
    g_probe.with_grid = t && t->ok && t->width && t->height && probe_texture(q->cb, t, to);
    readback_send(q->cb, &g_probe.copy);
    g_probe.present = n;
    g_probe.format = t ? t->format : 0;
    g_probe.tslot = tslot;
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
 * from 5 on come with the periodic diagnostic frames (diag_plan). The log
 * says which cuts were made, and what crop the window has. */
enum { PANE_ALL, PANE_MENU, PANE_CORNER, SHOT_PANES };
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
/* The picture, made at the first dump, and the dump it holds from its copy to
   the file's end. The launcher's main thread reads both as it writes the
   file (o2n/diagfile.h): nothing changes here while that is busy. */
static struct {
    DkMemBlock mem;
    DkImage img;
    bool asked, failed; /* for its memory; it got none */
    Readback copy;
    struct {
        uint32_t file; /* the number in its name */
        uint32_t slot; /* the window texture, */
        Size2 size;    /* and its size */
        uint64_t present;
        int32_t crop[4]; /* what the window showed of it */
        DkImageRect pane[SHOT_PANES]; /* what each shows of the texture */
    } dump;
} g_shot;

/* The number of the file for present n; 0: none. */
static uint32_t shot_file(uint64_t n)
{
    static const uint16_t k_after_first[] = {301, 1201, 2401}; /* files 2, 3 and 4 */
    if (!g_o2n_gfx.diagnostics || n == 600) {
        return g_o2n_gfx.diagnostics;
    }
    const int64_t since = diag_since(n);
    if (since < 0) {
        return 0;
    }
    for (uint32_t i = 0; i < 3; i++) {
        if (since == k_after_first[i]) {
            return 2 + i;
        }
    }
    const uint32_t periodic = diag_plan(n - 1).periodic;
    return periodic ? 4 + periodic : 0;
}

/* Row `row` of the picture as the file has it: B, G, R. The memory is uncached
   for the CPU, so each texel is read once. */
static void shot_row(const volatile uint32_t *picture, uint32_t row, uint8_t out[SHOT_ROW])
{
    const volatile uint32_t *texel = picture + (size_t)row * SHOT_W;
    for (uint8_t *const end = out + SHOT_ROW; out < end; out += 3) {
        const uint32_t rgb = __builtin_bswap32(*texel++) >> 8;
        memcpy(out, &rgb, 3);
    }
}

/* Up to max bytes of the file from byte `at` on: the header, then the rows
   from the bottom up. Runs on the launcher main thread. */
static size_t shot_fill(O2nDiagFile *file, uint64_t at, uint8_t *buf, size_t max)
{
    if (at < SHOT_HDR) {
        const size_t left = SHOT_HDR - (size_t)at, n = left < max ? left : max;
        memcpy(buf, k_shot_hdr + at, n);
        return n;
    }
    static uint8_t part[SHOT_ROW]; /* a row that buf does not get whole */
    size_t done = 0;
    for (size_t n; done < max && at < file->size; at += n, done += n) {
        const uint32_t pixel = (uint32_t)(at - SHOT_HDR), up = pixel / SHOT_ROW;
        const uint32_t skip = pixel % SHOT_ROW;
        const size_t room = max - done;
        n = SHOT_ROW - skip < room ? SHOT_ROW - skip : room;
        const bool whole = n == SHOT_ROW;
        shot_row(file->ctx, SHOT_H - 1 - up, whole ? buf + done : part);
        if (!whole) {
            memcpy(buf + done, part + skip, n);
        }
    }
    return done;
}

static void shot_done(O2nDiagFile *file, bool ok)
{
    (void)file;
    const DkImageRect *const menu = &g_shot.dump.pane[PANE_MENU];
    const DkImageRect *const corner = &g_shot.dump.pane[PANE_CORNER];
    const int32_t *const crop = g_shot.dump.crop;
    O2N_INFO("NVN: screen-%u.bmp %s: present %lu from window texture slot %u (%ux%u, cropped by "
             "the window to %d,%d %dx%d) in %ux%u: scaled, then 1:1 from %u,%u and from %u,%u",
             g_shot.dump.file, ok ? "is written" : "could not be written",
             LU(g_shot.dump.present), g_shot.dump.slot, g_shot.dump.size.w, g_shot.dump.size.h,
             crop[0], crop[1], crop[2], crop[3], SHOT_W, SHOT_H, menu->x, menu->y, corner->x,
             corner->y);
}

static O2nDiagFile g_shot_file = {.size = SHOT_FILE, .fill = shot_fill, .done = shot_done};

/* Hands the file over once the GPU has made the picture. */
static void shot_send(void)
{
    if (!readback_landed(&g_shot.copy)) {
        return;
    }
    char *const path = g_shot_file.path;
    g_shot_file.ctx = dkMemBlockGetCpuAddr(g_shot.mem);
    o2n_log_path(path, sizeof(g_shot_file.path), "screen-%u.bmp", g_shot.dump.file);
    if (!o2n_diagfile_post(&g_shot_file)) {
        O2N_ERR("NVN: screen dump: no %s this time, as too many diagnostic files wait to be "
                "written", path);
    }
}

/* The start of a crop of n texels that wants to begin at `at` of `size`. */
static uint32_t crop_start(uint32_t at, uint32_t n, uint32_t size)
{
    return at + n <= size ? at : size - n;
}

/* Has the dump the image the panes are copied into? Asked for once a run. */
static bool shot_ready(void)
{
    if (g_shot.asked) {
        return !g_shot.failed;
    }
    g_shot.asked = true;
    DkImageLayout layout;
    rgba_layout(&layout, DkImageFlags_Usage2DEngine | DkImageFlags_PitchLinear, SHOT_W, SHOT_H,
                SHOT_W * 4u);
    const DkMemBlockMaker block = block_maker(
        (uint32_t)dkImageLayoutGetSize(&layout),
        DkMemBlockFlags_Image | DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    g_shot.mem = memblock_create(&block);
    g_shot.failed = !g_shot.mem;
    if (g_shot.failed) {
        ONCE("NVN: screen dump is off: it got no memory");
        return false;
    }
    dkImageInitialize(&g_shot.img, &layout, g_shot.mem, 0);
    return true;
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
        [PANE_ALL] = {{0, 0, 0, t->width, t->height, 1}, SHOT_W, SHOT_PANE,
                      DkBlitFlag_FilterLinear},
        [PANE_MENU] = {{crop_start(t->width / 5, cw, t->width),
                        crop_start(t->height / 4, ch, t->height), 0, cw, ch, 1}, cw, ch, 0},
        [PANE_CORNER] = {{0, 0, 0, cw, ch, 1}, cw, ch, 0},
    };
    DkImageView from, to;
    dkImageViewDefaults(&from, &t->img);
    from.format = nvn_window_raw_format(t->format); /* as the present copies it */
    dkImageViewDefaults(&to, &g_shot.img);
    /* After the picture's copy; the panes do not overlap. */
    dkCmdBufBarrier(cb, DkBarrier_Full, 0);
    for (uint32_t i = 0; i < SHOT_PANES; i++) {
        const DkImageRect at = {0, i * SHOT_PANE, 0, pane[i].w, pane[i].h, 1};
        g_shot.dump.pane[i] = pane[i].from;
        dkCmdBufBlitImage(cb, &from, &pane[i].from, &to, &at, pane[i].flags, 0);
    }
}

/* The dump of present n of window w, in q's commands after the picture's copy.
   t: its texture, NULL or without an image if there is none. */
static void shot_record(NvnQueueHost *q, const NvnWinHost *w, const NvnTexHost *t, uint32_t slot,
                        uint64_t n)
{
    const uint32_t file = g_shot.copy.under_way || g_shot.failed ? 0 : shot_file(n);
    if (!file || !t || !t->ok || !t->width || !t->height) {
        return;
    }
    if (o2n_diagfile_busy(&g_shot_file)) {
        ONCE("NVN: screen dump: the file before is still being written, so one is left out");
        return;
    }
    if (!shot_ready()) {
        return;
    }
    shot_copy(q->cb, t);
    readback_send(q->cb, &g_shot.copy);
    /* For the file's log line. */
    g_shot.dump.file = file;
    g_shot.dump.present = n;
    g_shot.dump.slot = slot;
    g_shot.dump.size = (Size2){t->width, t->height};
    memcpy(g_shot.dump.crop, w->shown_crop, sizeof(g_shot.dump.crop));
}
