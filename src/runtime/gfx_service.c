/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The graphics service thread: a libnx thread that does what the hooks of
   gfx_hooks.c need libnx for (nvdrv, vi, the window) and all of deko3d's work.

   The picture has two homes. libnx's default window belongs to the runtime's
   own am session, and refuses buffers once that closes at game entry: it is for
   the boot only. The game's window is a layer that am makes for the game's own
   ISelfController, opened with the runtime's vi session at the first call that
   needs the display. nvdrv, nvmap and the fences are opened here once and stay
   open (libnx counts), so they outlive the runtime's sm session. */

#include <switch.h>

#include <stdio.h>
#include <string.h>

#include "o2n/config.h"
#include "o2n/gate.h"
#include "o2n/gfx.h"
#include "o2n/iface.h"
#include "o2n/ipc.h"
#include "o2n/log.h"

#define LU(x) ((unsigned long)(x))
#define WIDTH O2N_OUTPUT_WIDTH
#define HEIGHT O2N_OUTPUT_HEIGHT
#define IMAGES 2

/* The two homes' framebuffers, for solid colours, and the one that is in use:
   NULL before the start, and once deko3d has the window. */
static Framebuffer g_boot_fb, g_game_fb;
static Framebuffer *g_shown;
static NWindow g_window; /* the game's */
static ViLayer g_layer;  /* and what it is on */
static u64 g_applet;     /* the resource user ID, read while the applet is open */

static Result libnx_error(u32 what)
{
    return MAKERESULT(Module_Libnx, what);
}

static uint64_t ms_since(u64 tick)
{
    return armTicksToNs(armGetSystemTick() - tick) / 1000000;
}

/* --- a solid colour ------------------------------------------------------------ */

/* A frame of one colour. All its pixels are the same, so the image's block
   layout does not matter. The CPU draws, so no fence goes either way. */
static Result present_solid(Framebuffer *fb, uint32_t pixel)
{
    s32 slot;
    const Result none_free = nwindowDequeueBuffer(fb->win, &slot, NULL);
    if (R_FAILED(none_free)) {
        return none_free;
    }
    const size_t pixels = fb->fb_size / sizeof(pixel);
    uint32_t *const image = (uint32_t *)fb->buf + slot * pixels;
    for (size_t i = 0; i < pixels; i++) {
        image[i] = pixel;
    }
    armDCacheFlush(image, fb->fb_size);
    const Result rc = nwindowQueueBuffer(fb->win, slot, NULL);
    if (R_SUCCEEDED(rc)) {
        __atomic_add_fetch(&g_o2n_gfx.frames, 1, __ATOMIC_RELAXED); /* the picture moves */
    }
    return rc;
}

/* rgb (0xRRGGBB) at level/256 of its brightness, as an RGBA8 pixel: red lowest,
   alpha on top. */
static uint32_t dimmed_pixel(uint32_t rgb, uint32_t level)
{
    const uint32_t r = (rgb >> 16 & 0xFF) * level >> 8, g = (rgb >> 8 & 0xFF) * level >> 8,
                   b = (rgb & 0xFF) * level >> 8;
    return 0xFF000000u | b << 16 | g << 8 | r;
}

/* rgb from a quarter of its brightness to all of it, over fade_ms: what moves
   shows that each frame arrives. Full brightness is the last frame. */
static Result fade_in(Framebuffer *fb, uint32_t rgb, uint64_t fade_ms)
{
    if (!fb) {
        return libnx_error(LibnxError_NotInitialized); /* deko3d has the window */
    }
    const u64 from = armGetSystemTick();
    uint32_t frames = 0;
    Result rc = 0;
    for (uint32_t level = 0; level < 256; frames++) {
        const uint64_t gone = ms_since(from);
        level = gone >= fade_ms ? 256 : 64 + (uint32_t)(192 * gone / fade_ms);
        rc = present_solid(fb, dimmed_pixel(rgb, level));
        if (R_FAILED(rc)) {
            break;
        }
    }
    O2N_INFO("gfx: showed colour %06x on the %s layer, %u frames in %lu ms: 0x%x", rgb,
             fb == &g_boot_fb ? "boot" : "game", frames, LU(ms_since(from)), rc);
    return rc;
}

/* --- video recording ------------------------------------------------------------ */

/* An am object of the game's; false: it has none. */
static bool game_object(O2nIface iface, Service *s)
{
    uint32_t session, object;
    if (!o2n_ipc_find_object(iface, &session, &object)) {
        return false;
    }
    *s = (Service){.session = session, .object_id = object};
    return true;
}

/* InitializeGamePlayRecording (66) with the buffer as transfer memory. False:
   it is said in the log why not. */
static bool record_give_buffer(Service *am, void *buffer)
{
    const u64 size = O2N_VIDEO_CAPTURE_BYTES;
    Handle memory = 0;
    Result rc = svcCreateTransferMemory(&memory, buffer, size, Perm_None);
    if (R_FAILED(rc)) {
        O2N_ERR("video_capture is off: the recording buffer cannot be made transfer memory: 0x%x",
                rc);
        return false;
    }
    rc = serviceDispatchIn(am, 66, size, .in_num_handles = 1, .in_handles = {memory});
    svcCloseHandle(memory); /* am has a handle of its own to it, or wants none */
    if (R_FAILED(rc)) {
        O2N_ERR("video_capture is off: am gave no recording buffer (InitializeGamePlayRecording on "
                "the game's object %u: 0x%x)",
                am->object_id, rc);
        O2N_ERR("video_capture: if the NSP was built before VideoCapture was turned on, build it "
                "anew and install that. If not, the system still has data of the old one: settings "
                "app, System, Home screen icons, and reboot after that");
        return false;
    }
    return true;
}

/* What the SDK does at start for a title with VideoCapture 1 in its NACP:
   InitializeGamePlayRecording, then SetGamePlayRecordingState (67). It has to
   be the game's own object, and before its layer: on the runtime's session am
   takes both, but records nothing once that is closed. So libnx's call is of
   no use. */
static void record_into(void *buffer)
{
    Service am;
    if (!game_object(O2N_IF_AM_APP_FUNCS, &am)) {
        O2N_ERR("video_capture is off: there is no IApplicationFunctions of the game's to ask");
        return;
    }
    if (!record_give_buffer(&am, buffer)) {
        return;
    }
    const u32 on = 1;
    const Result rc = serviceDispatchIn(&am, 67, on);
    if (R_FAILED(rc)) {
        O2N_ERR("video_capture is off: SetGamePlayRecordingState(1) gave 0x%x", rc);
        return;
    }
    O2N_INFO("video_capture: recording is on, with the buffer at am (through the game's "
             "IApplicationFunctions, object %u): hold Capture to save a clip",
             am.object_id);
}

/* The buffer that the setting reserved, the first time only: whatever comes of
   it, am refuses a second one. */
static void *record_buffer_once(void)
{
    static bool taken;
    const uint64_t buffer = taken ? 0 : g_o2n_gfx.record_buf;
    taken |= buffer != 0;
    return (void *)(uintptr_t)buffer;
}

/* --- the game's window ------------------------------------------------------------ */

/* The binder object a layer's parcel names, its third word. False: of the
   `size` bytes vi says it wrote, that is not one of them. */
static bool parcel_binder(const u8 *parcel, u64 room, u64 size, u32 *binder)
{
    enum { WORD = 2 * sizeof(u32) };
    ParcelHeader head;
    memcpy(&head, parcel, sizeof(head));
    const u64 end = (u64)head.payload_off + head.payload_size;
    if (size > room || end > size || head.payload_size < WORD + sizeof(*binder)) {
        return false;
    }
    memcpy(binder, parcel + head.payload_off + WORD, sizeof(*binder));
    return true;
}

/* vi's OpenLayer for a layer of the game's applet; *binder is its queue. libnx
   would send the runtime's own applet. */
static Result open_layer(u64 layer, u32 *binder)
{
    alignas(8) u8 reply[0x100];
    const u32 to = SfBufferAttr_Out | SfBufferAttr_HipcMapAlias;
    const struct {
        ViDisplayName display;
        u64 layer, applet;
    } in = {{"Default"}, layer, g_applet};
    u64 size = 0;
    const Result rc =
        serviceDispatchInOut(viGetSession_IApplicationDisplayService(), 2020, in, size,
                             .buffers = {{reply, sizeof(reply)}}, .buffer_attrs = {to},
                             .in_send_pid = true);
    O2N_INFO("gfx: vi OpenLayer(%lu, aruid 0x%lx): 0x%x, parcel %lu bytes", LU(layer),
             LU(g_applet), rc, LU(size));
    if (R_SUCCEEDED(rc) && !parcel_binder(reply, sizeof(reply), size, binder)) {
        O2N_ERR("gfx: vi's OpenLayer gave a parcel that is cut short");
        return libnx_error(LibnxError_BadInput);
    }
    return rc;
}

/* A layer that am makes for the game's own ISelfController, opened, in
   g_layer. */
static Result make_game_layer(void)
{
    Service self;
    if (!game_object(O2N_IF_AM_SELF, &self)) {
        O2N_ERR("gfx: a layer needs the game's ISelfController, which is not open yet");
        return libnx_error(LibnxError_NotFound);
    }
    u64 id = 0;
    u32 binder = 0;
    Result rc = serviceDispatchOut(&self, 40, id);
    O2N_INFO("gfx: a managed layer from the game's ISelfController (object %u): 0x%x, its id is "
             "%lu",
             self.object_id, rc, LU(id));
    if (R_SUCCEEDED(rc)) {
        rc = open_layer(id, &binder);
    }
    if (R_SUCCEEDED(rc)) {
        g_layer = (ViLayer){.layer_id = id, .igbp_binder_obj_id = binder, .initialized = true};
    }
    return rc;
}

/* g_window on g_layer, with a framebuffer of ours. */
static Result make_game_window(void)
{
    Result rc = viSetLayerScalingMode(&g_layer, ViScalingMode_FitToLayer);
    if (R_FAILED(rc)) {
        O2N_INFO("gfx: the layer's scaling mode stays as it is: SetLayerScalingMode gave 0x%x", rc);
    }
    rc = nwindowCreateFromLayer(&g_window, &g_layer);
    if (R_FAILED(rc)) {
        O2N_ERR("gfx: window on the game layer (binder %u): 0x%x", g_layer.igbp_binder_obj_id, rc);
        return rc;
    }
    rc = framebufferCreate(&g_game_fb, &g_window, WIDTH, HEIGHT, PIXEL_FORMAT_RGBA_8888, IMAGES);
    if (R_FAILED(rc)) {
        O2N_ERR("gfx: the game layer has no framebuffer: 0x%x", rc);
        nwindowClose(&g_window);
    }
    return rc;
}

/* Again after deko3d took the window (a game that makes its NVN window anew):
   a new layer. */
static Result open_game_window(void)
{
    if (g_shown == &g_game_fb) {
        return 0;
    }
    void *const record = record_buffer_once();
    if (record) {
        record_into(record);
    }
    Result rc = make_game_layer();
    if (R_SUCCEEDED(rc)) {
        rc = make_game_window();
    }
    if (R_FAILED(rc)) {
        return rc;
    }
    g_shown = &g_game_fb;
    g_o2n_gfx.window = &g_window;
    O2N_INFO("gfx: the game layer is there: id %lu, binder %u, a framebuffer of %ux%u with %u "
             "images; uptime %lu ms",
             LU(g_layer.layer_id), g_layer.igbp_binder_obj_id, WIDTH, HEIGHT, IMAGES,
             LU(ms_since(0)));
    return 0;
}

/* No solid colour from now on: the window of the framebuffer in use is free
   for another who draws. */
static void close_shown(void)
{
    Framebuffer *const last = g_shown;
    g_shown = NULL;
    framebufferClose(last);
}

/* The game's window, for deko3d alone from now on. */
void *o2n_gfx_take_window(void)
{
    const bool open = R_SUCCEEDED(open_game_window());
    if (open) {
        close_shown();
        g_o2n_gfx.nvn_window = open;
        O2N_INFO("gfx: the game layer is NVN's now and its framebuffer closed; uptime %lu ms",
                 LU(ms_since(0)));
    }
    return open ? &g_window : NULL;
}

/* Whether the window has an image to take within ns. Its event stays set for
   nwindowDequeueBuffer's own wait. */
bool o2n_gfx_image_wait(uint64_t ns)
{
    Event *free_image = &g_window.event;
    return !eventActive(free_image) ||
           R_VALUE(svcWaitSynchronizationSingle(free_image->revent, ns)) !=
               KERNELRESULT(TimedOut);
}

/* --- vsync --------------------------------------------------------------------------- */

/* The default display and its vsync event, both kept for the whole run: the
   game waits on the event's handle. */
static struct {
    ViDisplay display;
    Event vsync;
} g_screen;

/* The default display can be open once in a process (vi 0x1272), and libnx's
   window opens it: app/Makefile leads that call here, where it is noted. */
Result __real_viOpenDisplay(const char *name, ViDisplay *display);
Result __wrap_viOpenDisplay(const char *name, ViDisplay *display)
{
    const Result rc = __real_viOpenDisplay(name, display);
    if (R_SUCCEEDED(rc) && !g_screen.display.initialized && strcmp(name, "Default") == 0) {
        g_screen.display = *display;
    }
    return rc;
}

static Result ask_for_vsync(void)
{
    ViDisplay *const display = &g_screen.display;
    Result rc = display->initialized ? 0 : viOpenDefaultDisplay(display);
    if (R_SUCCEEDED(rc)) {
        rc = viGetDisplayVsyncEvent(display, &g_screen.vsync);
    }
    O2N_INFO("gfx: vi display %lu vsync event: 0x%x", LU(display->display_id), rc);
    return rc;
}

/* The readable handle of the display's vsync event goes to *out, which can lie
   anywhere in a message of the game's. A refusal is not kept: the next call
   asks again. */
uint32_t o2n_gfx_vsync_handle(void *out)
{
    const Result rc = eventActive(&g_screen.vsync) ? 0 : ask_for_vsync();
    if (R_SUCCEEDED(rc)) {
        memcpy(out, &g_screen.vsync.revent, sizeof(Handle));
    }
    return rc;
}

/* --- the thread ------------------------------------------------------------------------ */

#define STALL_LOOK_NS 250000000 /* with the overlay: looks for a game that stopped */
#define IMAGE_LOOK_NS 250000    /* a present waits for a free image; new work wakes at once */

static Result serve(uint32_t op, const uint64_t arg[2])
{
    /* Nearly all of them: each rpc of nvn.c. */
    if (op == O2N_GFX_OP_RUN) {
        const O2nGfxFn job = (O2nGfxFn)(uintptr_t)arg[0];
        return job((void *)(uintptr_t)arg[1]);
    }
    if (op == O2N_GFX_OP_OPEN_LAYER) {
        return open_game_window();
    }
    if (op == O2N_GFX_OP_SHOW) {
        return fade_in(g_shown, (uint32_t)arg[0], (uint32_t)arg[1]);
    }
    O2N_ERR("gfx: the service thread knows no operation %u", op);
    return libnx_error(LibnxError_BadInput);
}

/* One thing to do: the request that waits (o2n/gfx.h), or a queued NVN call.
   A request comes after the work queued before it, whose submits, fences and
   presents it has to see, but not after later work, so it is looked at between
   any two calls. One whose answer the queue cannot change is served early.
   False: there was nothing. */
static bool step(void)
{
    uint64_t arg[2];
    uint32_t seq;
    const uint32_t op = o2n_gfx_peek(arg, &seq);
    if (op == O2N_GFX_OP_NONE) {
        return o2n_nvn_post_step();
    }
    if (!o2n_nvn_request_ready() && (o2n_nvn_serve_early() || o2n_nvn_post_step())) {
        return true;
    }
    o2n_gfx_serve_done(serve(op, arg));
    return true;
}

/* Sleeps until there may be work again: another ring than `bell`, or an image
   for a present that waits. True: neither came for so long that the game may
   have stopped. */
static bool sleep_long(uint32_t bell, bool overlay)
{
    const bool image = o2n_nvn_presents_pending();
    const uint64_t at_most = image ? IMAGE_LOOK_NS : overlay ? STALL_LOOK_NS : UINT64_MAX;
    const bool rung = o2n_gfx_wait_bell(bell, at_most);
    return !image && !rung;
}

static void service_main(void *arg)
{
    for (;;) {
        const bool overlay = g_o2n_gfx.nvn_window && g_o2n_gfx.overlay;
        const uint32_t bell = o2n_gfx_bell(); /* first: what rings from here on is not missed */
        o2n_nvn_ts_serve();
        /* The overlay's look for a game that stopped: also when this thread is
           busy, or that would hide a stall. */
        const bool look = step() || sleep_long(bell, overlay);
        if (look && overlay) {
            o2n_nvn_show_stall();
        }
    }
}

/* In place of the system's graphics services, which are processes of their own,
   it runs above all the game's threads (28 to 59), and blocks when it has
   nothing to do. Among them, or on one core, a game thread that spins could
   starve it. Its ideal core is not the main thread's (0). With fourth_core it
   is 3, with the system's services: then the game's workers on core 2 keep
   theirs, and the kernel moves this thread to an idle one while a service has
   core 3. */
#define SERVICE_STACK 0x20000
#define SERVICE_PRIORITY 26

/* The thread for the process's whole life, and where it is. */
static struct {
    Thread thread;
    int ideal;
    uint32_t cores; /* a bit for each it may run on */
} g_service;

static Result create_on(int ideal, uint32_t cores)
{
    g_service.ideal = ideal;
    g_service.cores = cores;
    return threadCreate(&g_service.thread, service_main, NULL, NULL, SERVICE_STACK,
                        SERVICE_PRIORITY, ideal);
}

/* Makes and starts it. */
static Result make_thread(void)
{
    const int usual = 2;
    Result rc = 0;
    if (g_o2n_gate.service3) {
        rc = create_on(3, 0xF);
        if (R_FAILED(rc)) {
            O2N_ERR("gfx: service thread refused on core 3: 0x%x; it goes to core %d, so "
                    "fourth_core does nothing",
                    rc, usual);
            g_o2n_gate.service3 = false;
        }
    }
    if (!g_o2n_gate.service3) {
        rc = create_on(usual, 0x7);
        if (R_FAILED(rc)) {
            return rc;
        }
    }
    Thread *const thread = &g_service.thread;
    rc = svcSetThreadCoreMask(thread->handle, -3, g_service.cores); /* -3: the ideal core stays */
    if (R_FAILED(rc)) {
        O2N_ERR("gfx: service thread cannot have core mask 0x%x: 0x%x; it remains on core %d",
                g_service.cores, rc, g_service.ideal);
    }
    rc = threadStart(thread);
    if (R_FAILED(rc)) {
        threadClose(thread);
    }
    return rc;
}

/* For those who look at the thread when something hangs, or want to know that
   there is one: 0 until it answers requests. */
uint32_t o2n_gfx_service_handle(void)
{
    const bool up = __atomic_load_n(&g_o2n_gfx.ready, __ATOMIC_ACQUIRE);
    return up ? g_service.thread.handle : 0;
}

/* --- the GPU driver's memory ----------------------------------------------------------- */

/* nvdrv keeps what it needs for this process in memory it gets from it: what a
   Switch 1 game gives nv::InitializeGraphics. libnx's 8 MiB is too little for a
   game with many GPU blocks: new nvmap handles then fail with 0x1000, and the
   driver's own process can stop, and the whole system with it. It is taken from
   the launcher's heap (O2N_LAUNCHER_HEAP). */
#define NV_MEMORY (24u << 20)
#define NV_MEMORY_LIBNX (8u << 20)
u32 __nx_nv_transfermem_size = NV_MEMORY;

/* The answer of nvdrv's GetStatus (6), as the SDK's nv::GetGraphicsMemoryInfo
   reads it. */
typedef struct {
    uint32_t size[4], unknown[4], error;
} NvStatus;

/* All zero when it fails. */
static Result nv_status(NvStatus *is)
{
    Service *const nv = nvGetServiceSession();
    NvStatus answer = {0};
    Result rc = libnx_error(LibnxError_NotInitialized);
    if (nv && serviceIsActive(nv)) {
        rc = serviceDispatchOut(nv, 6, answer);
    }
    *is = R_SUCCEEDED(rc) ? answer : (NvStatus){0};
    return rc;
}

static bool nv_full(const NvStatus *is)
{
    return is->error == O2N_NV_OUT_OF_MEMORY;
}

/* For those outside: the sizes and the error. */
uint32_t o2n_nv_status(uint32_t sizes[4], uint32_t *nv_error)
{
    NvStatus is;
    const Result rc = nv_status(&is);
    memcpy(sizes, is.size, sizeof(is.size));
    *nv_error = is.error;
    return rc;
}

/* The four sizes as log lines show them. */
typedef struct {
    char s[48];
} NvSizes;

static NvSizes nv_sizes(const NvStatus *is)
{
    NvSizes text;
    snprintf(text.s, sizeof(text.s), "%u/%u/%u/%u KiB", is->size[0] >> 10, is->size[1] >> 10,
             is->size[2] >> 10, is->size[3] >> 10);
    return text;
}

void o2n_nv_status_text(char *buf, size_t cap)
{
    NvStatus is;
    const Result rc = nv_status(&is);
    if (R_FAILED(rc)) {
        snprintf(buf, cap, "nvdrv gave no status: 0x%x", rc);
        return;
    }
    snprintf(buf, cap, "%u MiB, GetStatus %s%s", __nx_nv_transfermem_size >> 20, nv_sizes(&is).s,
             nv_full(&is) ? ", OUT OF MEMORY (0x1000)" : "");
}

/* True, and the game is stopped, when that memory is used up. */
bool o2n_nv_out_of_memory(const char *what)
{
    static bool stopped;
    NvStatus is;
    if (R_FAILED(nv_status(&is)) || !nv_full(&is)) {
        return false;
    }
    if (!__atomic_exchange_n(&stopped, true, __ATOMIC_ACQ_REL)) {
        O2N_ERR("gfx: the %u MiB that the GPU driver has for this process are used up (GetStatus "
                "0x1000, %s) after %s. The game stops here, as with the Switch 1 SDK: going on "
                "would let the GPU driver stop the whole system",
                __nx_nv_transfermem_size >> 20, nv_sizes(&is).s, what);
        o2n_gate_stop_what(O2N_STOP_GPU_MEMORY, is.error, is.size[0], 0,
                           "GPU driver memory used up");
    }
    return true;
}

/* nvdrv with NV_MEMORY, or with what libnx gives it when that is refused. */
static Result open_nvdrv(void)
{
    const Result rc = nvInitialize();
    if (R_SUCCEEDED(rc) || __nx_nv_transfermem_size == NV_MEMORY_LIBNX) {
        return rc;
    }
    O2N_ERR("gfx: nvdrv did not open with %u MiB of transfer memory (0x%x); now with the %u "
            "MiB libnx takes, which can be too few for a game with many memory pools",
            __nx_nv_transfermem_size >> 20, rc, NV_MEMORY_LIBNX >> 20);
    __nx_nv_transfermem_size = NV_MEMORY_LIBNX;
    return open_nvdrv();
}

/* nvdrv, nvmap and the fences, all to stay open. */
static Result open_nv(void)
{
    Result rc = open_nvdrv();
    if (R_FAILED(rc)) {
        return rc;
    }
    /* SetGraphicsFirmwareMemoryMarginEnabled, which the SDK sends after
       Initialize, and libnx does not. */
    const u64 on = 1;
    const Result margin = serviceDispatchIn(nvGetServiceSession(), 13, on);
    char status[96];
    o2n_nv_status_text(status, sizeof(status));
    O2N_INFO("gfx: nvdrv up; GPU driver memory %s; firmware memory margin on: 0x%x", status,
             margin);
    rc = nvMapInit();
    return R_FAILED(rc) ? rc : nvFenceInit();
}

/* --- the start -------------------------------------------------------------------------- */

/* The start's failures: what did not work, and with what. */
static bool no_graphics(const char *what, Result rc)
{
    O2N_ERR("gfx: %s: 0x%x; no graphics", what, rc);
    return false;
}

bool o2n_gfx_service_start(void)
{
    g_applet = appletGetAppletResourceUserId();
    Result rc = open_nv();
    if (R_FAILED(rc)) {
        return no_graphics("nv services", rc);
    }
    NWindow *const window = nwindowGetDefault();
    if (!nwindowIsValid(window)) {
        O2N_ERR("gfx: no graphics: there is no default window from libnx");
        return false;
    }
    rc = framebufferCreate(&g_boot_fb, window, WIDTH, HEIGHT, PIXEL_FORMAT_RGBA_8888, IMAGES);
    if (R_FAILED(rc)) {
        return no_graphics("framebuffer on the default window", rc);
    }
    g_shown = &g_boot_fb; /* before the thread, which reads it */
    rc = make_thread();
    if (R_FAILED(rc)) {
        close_shown();
        return no_graphics("service thread", rc);
    }
    /* From here on requests are answered. */
    __atomic_store_n(&g_o2n_gfx.ready, true, __ATOMIC_RELEASE);
    O2N_INFO("gfx: ready for aruid 0x%lx: a framebuffer of %ux%u with %u images on the boot layer, "
             "%u bytes each; service thread at priority %d on cores 0x%x, ideal core %d",
             LU(g_applet), WIDTH, HEIGHT, IMAGES, g_boot_fb.fb_size, SERVICE_PRIORITY,
             g_service.cores, g_service.ideal);
    return true;
}
