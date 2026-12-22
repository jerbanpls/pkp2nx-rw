/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include <stdio.h>
#include <string.h>
#include <switch.h>

#include "o2n/config.h"
#include "o2n/gate.h"
#include "o2n/gfx.h"
#include "o2n/iface.h"
#include "o2n/ipc.h"
#include "o2n/log.h"

#define FB_WIDTH O2N_OUTPUT_WIDTH
#define FB_HEIGHT O2N_OUTPUT_HEIGHT
#define FB_COUNT 2u
#define SERVICE_STACK 0x20000u
#define SERVICE_PRIORITY 26
#define SERVICE_CORE 2
#define SERVICE_CORE_MASK 0x7
#define NVN_IDLE_NS 250000000ull
#define NVN_PP_SLICE_NS 250000ull
#define O2N_NV_TRANSFERMEM (24u << 20)
#define LIBNX_NV_TRANSFERMEM (8u << 20)

u32 __nx_nv_transfermem_size = O2N_NV_TRANSFERMEM;

static Framebuffer g_boot_fb;
static Framebuffer g_game_fb;
static NWindow g_game_win;
static ViLayer g_game_layer;
static Framebuffer *g_cur;
static u64 g_aruid;
static Thread g_thread;
static ViDisplay g_display;

extern Result __real_viOpenDisplay(const char *name, ViDisplay *d);

static Result present_solid(Framebuffer *fb, uint32_t rgba) {
    s32 slot = 0;
    Result rc = nwindowDequeueBuffer(fb->win, &slot, NULL);
    if (R_FAILED(rc))
        return rc;
    uint32_t *p = (uint32_t *)((uint8_t *)fb->buf + (size_t)slot * fb->fb_size);
    size_t words = fb->fb_size / 4u;
    for (size_t i = 0; i < words; i++)
        p[i] = rgba;
    armDCacheFlush(p, fb->fb_size);
    return nwindowQueueBuffer(fb->win, slot, NULL);
}

static unsigned long uptime_ms(void) {
    return (unsigned long)(armTicksToNs(armGetSystemTick()) / 1000000ull);
}

static Result show(uint32_t rgb, uint32_t ms) {
    if (!g_cur)
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    uint64_t start = armGetSystemTick();
    uint32_t frames = 0;
    uint64_t el = 0;
    Result rc = 0;
    for (;;) {
        el = armTicksToNs(armGetSystemTick() - start) / 1000000ull;
        uint32_t level = (el >= ms) ? 256u : (uint32_t)(64u + (192ull * el / ms));
        uint32_t r = ((rgb >> 16) & 0xFFu) * level >> 8;
        uint32_t g = ((rgb >> 8) & 0xFFu) * level >> 8;
        uint32_t b = (rgb & 0xFFu) * level >> 8;
        uint32_t packed = 0xFF000000u | (b << 16) | (g << 8) | r;
        rc = present_solid(g_cur, packed);
        if (R_FAILED(rc))
            break;
        frames++;
        __atomic_fetch_add(&g_o2n_gfx.frames, 1u, __ATOMIC_RELAXED);
        if (el >= ms)
            break;
    }
    O2N_INFO("gfx: colour %06x on the %s layer: %u frames in %lu ms, result 0x%x",
             rgb, g_cur == &g_boot_fb ? "boot" : "game", frames, (unsigned long)el, rc);
    return rc;
}

static void record_start(void) {
    static bool done = false;
    if (done || g_o2n_gfx.record_buf == 0u)
        return;
    done = true;

    Handle session = 0;
    uint32_t obj = 0;
    if (!o2n_ipc_find_object(O2N_IF_AM_APP_FUNCS, &session, &obj)) {
        O2N_ERR("video_capture: the game holds no IApplicationFunctions; recording is off");
        return;
    }

    Service s = {0};
    s.session = session;
    s.own_handle = 0;
    s.object_id = obj;
    s.pointer_buffer_size = 0;

    Handle tmem = 0;
    Result rc = svcCreateTransferMemory(&tmem, (void *)(uintptr_t)g_o2n_gfx.record_buf,
                                        O2N_VIDEO_CAPTURE_BYTES, Perm_None);
    if (R_FAILED(rc)) {
        O2N_ERR("video_capture: creating transfer memory failed: 0x%x", rc);
        return;
    }

    uint64_t size = O2N_VIDEO_CAPTURE_BYTES;
    rc = serviceDispatchIn(&s, 66, size,
                           .in_num_handles = 1,
                           .in_handles = {tmem});
    svcCloseHandle(tmem);
    if (R_FAILED(rc)) {
        O2N_ERR("video_capture: InitializeGamePlayRecording failed: 0x%x (rebuild the NSP or clear cached data)", rc);
        return;
    }

    uint32_t state = 1u;
    rc = serviceDispatchIn(&s, 67, state);
    if (R_FAILED(rc)) {
        O2N_ERR("video_capture: SetGamePlayRecordingState failed: 0x%x", rc);
        return;
    }
    O2N_INFO("video_capture: recording on via IApplicationFunctions object %u", obj);
}

static Result open_game_layer(void) {
    if (g_cur == &g_game_fb)
        return 0;

    record_start();

    Handle self_sess = 0;
    uint32_t self_obj = 0;
    if (!o2n_ipc_find_object(O2N_IF_AM_SELF, &self_sess, &self_obj)) {
        O2N_ERR("gfx: the game holds no ISelfController");
        return MAKERESULT(Module_Libnx, LibnxError_NotFound);
    }

    Service self_srv = {0};
    self_srv.session = self_sess;
    self_srv.own_handle = 0;
    self_srv.object_id = self_obj;
    self_srv.pointer_buffer_size = 0;

    u64 layer_id = 0;
    Result rc = serviceDispatchOut(&self_srv, 40, layer_id);
    O2N_INFO("gfx: CreateManagedDisplayLayer on ISelfController %u: 0x%x (layer %lu)",
             self_obj, rc, (unsigned long)layer_id);
    if (R_FAILED(rc))
        return rc;

    struct {
        ViDisplayName display_name;
        u64 layer_id;
        u64 aruid;
    } in = {{"Default"}, layer_id, g_aruid};
    alignas(8) uint8_t parcel[0x100];
    memset(parcel, 0, sizeof(parcel));
    u64 parcel_size = 0;
    rc = serviceDispatchInOut(viGetSession_IApplicationDisplayService(), 2020, in, parcel_size,
                              .in_send_pid = true,
                              .buffer_attrs = {SfBufferAttr_Out | SfBufferAttr_HipcMapAlias},
                              .buffers = {{parcel, sizeof(parcel)}});
    O2N_INFO("gfx: OpenLayer(layer %lu, aruid 0x%lx): 0x%x (parcel %lu bytes)",
             (unsigned long)layer_id, (unsigned long)g_aruid, rc, (unsigned long)parcel_size);
    if (R_FAILED(rc))
        return rc;

    const ParcelHeader *hdr = (const ParcelHeader *)parcel;
    if (parcel_size > sizeof(parcel) || hdr->payload_off > parcel_size ||
        hdr->payload_off + hdr->payload_size > parcel_size || hdr->payload_size < 12u) {
        O2N_ERR("gfx: OpenLayer returned a short parcel (%lu bytes)", (unsigned long)parcel_size);
        return MAKERESULT(Module_Libnx, LibnxError_BadInput);
    }

    const uint32_t *payload = (const uint32_t *)(parcel + hdr->payload_off);
    memset(&g_game_layer, 0, sizeof(g_game_layer));
    g_game_layer.layer_id = layer_id;
    g_game_layer.igbp_binder_obj_id = payload[2];
    g_game_layer.initialized = true;

    rc = viSetLayerScalingMode(&g_game_layer, ViScalingMode_FitToLayer);
    if (R_FAILED(rc))
        O2N_INFO("gfx: viSetLayerScalingMode failed: 0x%x", rc);

    rc = nwindowCreateFromLayer(&g_game_win, &g_game_layer);
    if (R_FAILED(rc)) {
        O2N_ERR("gfx: nwindowCreateFromLayer failed: 0x%x", rc);
        return rc;
    }

    rc = framebufferCreate(&g_game_fb, &g_game_win, FB_WIDTH, FB_HEIGHT,
                           PIXEL_FORMAT_RGBA_8888, FB_COUNT);
    if (R_FAILED(rc)) {
        O2N_ERR("gfx: game framebufferCreate failed: 0x%x", rc);
        nwindowClose(&g_game_win);
        return rc;
    }

    g_cur = &g_game_fb;
    g_o2n_gfx.window = &g_game_win;
    O2N_INFO("gfx: game layer %lu (binder %u) open: %ux%u x%u at %lu ms",
             (unsigned long)layer_id, g_game_layer.igbp_binder_obj_id,
             FB_WIDTH, FB_HEIGHT, FB_COUNT, uptime_ms());
    return 0;
}

static Result serve(uint32_t op, const uint64_t a[2]) {
    switch (op) {
    case O2N_GFX_OP_SHOW:
        return show((uint32_t)a[0], (uint32_t)a[1]);
    case O2N_GFX_OP_OPEN_LAYER:
        return open_game_layer();
    case O2N_GFX_OP_RUN: {
        O2nGfxFn fn = (O2nGfxFn)(uintptr_t)a[0];
        return fn((void *)(uintptr_t)a[1]);
    }
    default:
        O2N_ERR("gfx: unknown service operation %u", op);
        return MAKERESULT(Module_Libnx, LibnxError_BadInput);
    }
}

static void service_main(void *arg) {
    (void)arg;
    for (;;) {
        bool overlay = g_o2n_gfx.nvn_window && g_o2n_gfx.overlay;
        uint32_t seq = o2n_gfx_bell();
        o2n_nvn_ts_serve();
        uint64_t a[2] = {0, 0};
        uint32_t op = o2n_gfx_peek(a, &seq);

        if (op != O2N_GFX_OP_NONE && o2n_nvn_request_ready()) {
            o2n_gfx_serve_done(serve(op, a));
        } else if (op != O2N_GFX_OP_NONE && o2n_nvn_serve_early()) {
            /* Answered early while queued work continues. */
        } else if (o2n_nvn_post_step()) {
            /* Executed one queued NVN command. */
        } else if (op != O2N_GFX_OP_NONE) {
            o2n_gfx_serve_done(serve(op, a));
        } else if (o2n_nvn_presents_pending()) {
            (void)o2n_gfx_wait_bell(seq, NVN_PP_SLICE_NS);
            continue;
        } else {
            if (!o2n_gfx_wait_bell(seq, overlay ? NVN_IDLE_NS : UINT64_MAX) && overlay)
                o2n_nvn_idle();
            continue;
        }

        if (overlay)
            o2n_nvn_idle();
    }
}

bool o2n_gfx_image_wait(uint64_t ns) {
    if (!eventActive(&g_game_win.event))
        return true;
    Result rc = svcWaitSynchronizationSingle(g_game_win.event.revent, (s64)ns);
    return R_VALUE(rc) != KERNELRESULT(TimedOut);
}

void *o2n_gfx_take_window(void) {
    if (g_cur != &g_game_fb) {
        if (R_FAILED(open_game_layer()))
            return NULL;
    }
    if (g_cur == &g_game_fb) {
        framebufferClose(&g_game_fb);
        g_cur = NULL;
        g_o2n_gfx.nvn_window = true;
        O2N_INFO("gfx: game window handed to NVN at %lu ms", uptime_ms());
    }
    return &g_game_win;
}

Result __wrap_viOpenDisplay(const char *name, ViDisplay *d) {
    Result rc = __real_viOpenDisplay(name, d);
    if (R_SUCCEEDED(rc) && !g_display.initialized && strcmp(name, "Default") == 0)
        g_display = *d;
    return rc;
}

uint32_t o2n_gfx_vsync_handle(void *out) {
    static Event vsync;
    static Result got = 1;
    if (got != 0) {
        got = g_display.initialized ? 0 : viOpenDefaultDisplay(&g_display);
        if (R_SUCCEEDED(got))
            got = viGetDisplayVsyncEvent(&g_display, &vsync);
        O2N_INFO("gfx: vsync event for display %lu: 0x%x",
                 (unsigned long)g_display.display_id, got);
        if (R_FAILED(got)) {
            Result err = got;
            got = 1;
            return err;
        }
    }
    *(uint32_t *)out = vsync.revent;
    return 0;
}

uint32_t o2n_gfx_service_handle(void) {
    return __atomic_load_n(&g_o2n_gfx.ready, __ATOMIC_ACQUIRE) ? g_thread.handle : 0u;
}

uint32_t o2n_nv_status(uint32_t sizes[4], uint32_t *nv_error) {
    struct {
        uint32_t sizes[8];
        uint32_t error;
    } out = {0};
    Service *s = nvGetServiceSession();
    Result rc = (s && serviceIsActive(s))
                    ? serviceDispatchOut(s, 6, out)
                    : MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    for (int i = 0; i < 4; i++)
        sizes[i] = R_SUCCEEDED(rc) ? out.sizes[i] : 0u;
    *nv_error = R_SUCCEEDED(rc) ? out.error : 0u;
    return rc;
}

void o2n_nv_status_text(char *buf, size_t cap) {
    uint32_t sz[4] = {0};
    uint32_t err = 0;
    uint32_t rc = o2n_nv_status(sz, &err);
    if (rc != 0u) {
        snprintf(buf, cap, "nvdrv GetStatus failed: 0x%x", rc);
        return;
    }
    snprintf(buf, cap, "%u MiB, GetStatus %u/%u/%u/%u KiB%s",
             __nx_nv_transfermem_size >> 20,
             sz[0] >> 10, sz[1] >> 10, sz[2] >> 10, sz[3] >> 10,
             err == O2N_NV_OUT_OF_MEMORY ? ", OUT OF MEMORY (0x1000)" : "");
}

bool o2n_nv_out_of_memory(const char *what) {
    static int stopped = 0;
    uint32_t sz[4] = {0};
    uint32_t err = 0;
    uint32_t rc = o2n_nv_status(sz, &err);
    if (rc != 0u || err != O2N_NV_OUT_OF_MEMORY)
        return false;
    int expected = 0;
    if (__atomic_compare_exchange_n(&stopped, &expected, 1, false,
                                    __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        O2N_ERR("nvdrv: OUT OF MEMORY (%u MiB transfer mem, GetStatus %u/%u/%u/%u KiB) during %s",
                __nx_nv_transfermem_size >> 20,
                sz[0] >> 10, sz[1] >> 10, sz[2] >> 10, sz[3] >> 10, what);
        o2n_gate_stop_what(O2N_STOP_GPU_MEMORY, err, sz[0], 0u, "GPU driver memory used up");
    }
    return true;
}

bool o2n_gfx_service_start(void) {
    g_aruid = appletGetAppletResourceUserId();

    Result rc = nvInitialize();
    if (R_FAILED(rc) && __nx_nv_transfermem_size != LIBNX_NV_TRANSFERMEM) {
        O2N_ERR("gfx: nvInitialize(%u MiB) failed: 0x%x; retrying with %u MiB",
                __nx_nv_transfermem_size >> 20, rc, LIBNX_NV_TRANSFERMEM >> 20);
        __nx_nv_transfermem_size = LIBNX_NV_TRANSFERMEM;
        rc = nvInitialize();
    }
    if (R_SUCCEEDED(rc)) {
        uint64_t on = 1u;
        Result mrc = serviceDispatchIn(nvGetServiceSession(), 13, on);
        char status[96];
        o2n_nv_status_text(status, sizeof(status));
        O2N_INFO("gfx: nvdrv %s; firmware margin result 0x%x", status, mrc);
        rc = nvMapInit();
        if (R_SUCCEEDED(rc))
            rc = nvFenceInit();
    }
    if (R_FAILED(rc)) {
        O2N_ERR("gfx: nvdrv/nvmap/nvfence init failed: 0x%x", rc);
        return false;
    }

    NWindow *win = nwindowGetDefault();
    if (!nwindowIsValid(win)) {
        O2N_ERR("gfx: default window is not valid");
        return false;
    }

    rc = framebufferCreate(&g_boot_fb, win, FB_WIDTH, FB_HEIGHT,
                           PIXEL_FORMAT_RGBA_8888, FB_COUNT);
    if (R_FAILED(rc)) {
        O2N_ERR("gfx: boot framebufferCreate failed: 0x%x", rc);
        return false;
    }

    int core = g_o2n_gate.service3 ? 3 : SERVICE_CORE;
    u64 mask = g_o2n_gate.service3 ? 0xFu : SERVICE_CORE_MASK;
    rc = threadCreate(&g_thread, service_main, NULL, NULL,
                      SERVICE_STACK, SERVICE_PRIORITY, core);
    if (R_FAILED(rc) && g_o2n_gate.service3) {
        O2N_ERR("gfx: creating service thread on core 3 failed: 0x%x; falling back to core %d",
                rc, SERVICE_CORE);
        g_o2n_gate.service3 = false;
        core = SERVICE_CORE;
        mask = SERVICE_CORE_MASK;
        rc = threadCreate(&g_thread, service_main, NULL, NULL,
                          SERVICE_STACK, SERVICE_PRIORITY, core);
    }
    if (R_SUCCEEDED(rc)) {
        Result crc = svcSetThreadCoreMask(g_thread.handle, -3, mask);
        if (R_FAILED(crc))
            O2N_ERR("gfx: svcSetThreadCoreMask(0x%lx) failed: 0x%x", (unsigned long)mask, crc);
        rc = threadStart(&g_thread);
        if (R_FAILED(rc))
            threadClose(&g_thread);
    }
    if (R_FAILED(rc)) {
        O2N_ERR("gfx: service thread start failed: 0x%x", rc);
        framebufferClose(&g_boot_fb);
        return false;
    }

    g_cur = &g_boot_fb;
    __atomic_store_n(&g_o2n_gfx.ready, true, __ATOMIC_RELEASE);
    O2N_INFO("gfx: service ready (aruid 0x%lx, %ux%u x%u, %u bytes/fb, prio %d, mask 0x%lx, core %d)",
             (unsigned long)g_aruid, FB_WIDTH, FB_HEIGHT, FB_COUNT,
             g_boot_fb.fb_size, SERVICE_PRIORITY, (unsigned long)mask, core);
    return true;
}
