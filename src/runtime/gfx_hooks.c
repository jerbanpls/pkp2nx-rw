/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The functions of the SDK that the runtime replaces: the graphics start, the
   loader of NVN, and the display (nn::vi), which end in calls of the service
   thread (gfx.c); then the table of all of them, with those of s2only.c. They
   run on the game's threads. */

#include <switch/kernel/svc.h>
#include <switch/result.h>
#include <switch/types.h>

#include "o2n/gate.h"
#include "o2n/gfx.h"
#include "o2n/ipc.h"
#include "o2n/log.h"
#include "o2n/s2only.h"
#include "o2n/util.h"

#include "word_lock.h"

/* Results the game gets from the functions below. */
#define RC_BAD_INPUT MAKERESULT(Module_Libnx, LibnxError_BadInput)
#define RC_NOT_INITIALIZED MAKERESULT(Module_Libnx, LibnxError_NotInitialized)
#define RC_ONE_LAYER MAKERESULT(Module_Libnx, LibnxError_AlreadyInitialized)
/* What nn::vi says to a display that is none: to QueryDisplayBufferMaxResolution
   and to GetDisplayVsyncEvent. */
#define RC_VI_NO_DISPLAY 0x272u
#define RC_VI_NO_DISPLAY_EVENT 0xc72u

#define NVN_NAME_MAX 64u

#define FN(f) ((uint64_t)(uintptr_t)(f))
#define MISSING FN(o2n_hook_missing_entry)

enum {
    H_INIT_GRAPHICS = 0,
    H_SET_ALLOCATOR,
    H_NVN_BOOTSTRAP,
    H_VI_INITIALIZE,
    H_VI_FINALIZE,
    H_VI_OPEN_DEFAULT_DISPLAY,
    H_VI_CLOSE_DISPLAY,
    H_VI_CREATE_LAYER,
    H_VI_DESTROY_LAYER,
    H_VI_GET_NATIVE_WINDOW,
    H_VI_SET_VRR,
    H_VI_HDR_EXTENDED,
    H_VI_HDR_STANDARD,
    H_VI_HDR_GAMUT,
    H_VI_HDR_GAMUT_CLEAR,
    H_VI_HDR_TONE,
    H_VI_HDR_TONE_CLEAR,
    H_VI_SWAP_EXT_CLEAR,
    H_VI_HDR_STATUS,
    H_VI_VRR_SUPPORTED,
    H_NV_INIT_CHECK,
    H_VI_BUFFER_MAX,
    H_VI_SWAP_EXT,
    H_VI_VSYNC_EVENT,
    H_IMPLEMENTED
};

/* Which hooks were called, a bit each. */
static uint64_t g_called[(O2N_HOOK_TABLE_MAX + 63u) / 64u];

/* nv, and the names NVN was asked for that have no function here: the stub of
   the same number stands for each (hook_asm.s). */
static bool g_nv_initialized;
static uint32_t g_nvn_lock; /* word_lock.h: for a new name */
static char g_nvn_names[O2N_NVN_STUBS][NVN_NAME_MAX];
static uint32_t g_nvn_count; /* of them; a name is there before it counts */
static bool g_nvn_full_told;
static uint32_t g_nvn_found; /* look-ups that did have one */

/* nn::vi's one display and its one layer. The game gets their addresses and
   only hands them back; the words are there in case the SDK looks. */
static uint32_t g_display = 0x4F32444Fu, g_layer = 0x4F32434Cu;
static bool g_layer_taken;
static uint32_t g_vi_users, g_display_opens;
static bool g_black_shown;

/* --- the first call of each hook ------------------------------------------------ */

static bool is_first(uint32_t hook) {
    const uint64_t bit = 1ull << (hook % 64u);
    return !(__atomic_fetch_or(&g_called[hook / 64u], bit, __ATOMIC_RELAXED) & bit);
}

/* Logged with where it came from: the frame is the hook's own. */
#define FIRST_CALL(hook)                                                                       \
    do {                                                                                       \
        if (is_first(hook)) {                                                                  \
            O2N_INFO("gfx: first call of %s; backtrace:", g_o2n_gfx_sdk.hooks[hook].name);         \
            o2n_gate_log_backtrace(O2N_LOG_INFO, FN(__builtin_frame_address(0)));              \
        }                                                                                      \
    } while (0)

/* The whole of a hook that has nothing to do on a Switch 1. */
#define NO_EFFECT(hook, call, what, ...)                                                       \
    do {                                                                                       \
        if (is_first(hook))                                                                    \
            O2N_INFO("nn::vi::" call ": does nothing, as a Switch 1 has no " what, ##__VA_ARGS__); \
    } while (0)

/* --- the ends of the game ------------------------------------------------------- */

typedef struct {
    char text[48];
} Place;

static Place place_of(uint64_t code) {
    Place p;
    o2n_gate_describe(code, p.text, sizeof(p.text));
    return p;
}

/* After its reason is logged. kind and hook: for the final report. */
static _Noreturn void end_game(uint32_t reason, uint64_t kind, uint64_t hook, uint64_t lr,
                               const char *what) {
    o2n_gate_stop_what(reason, kind, hook, lr, what);
    o2n_gate_park();
}

/* From hook_asm.s: a function of the table without one of ours. */
_Noreturn void o2n_hook_missing(uint32_t idx, uint64_t lr, uint64_t fp) {
    const char *const name = idx < g_o2n_gfx_sdk.hook_count ? g_o2n_gfx_sdk.hooks[idx].name : "?";
    O2N_ERR("%s does nothing here (in the SDK it talks to the Switch 2's graphics supervisor); "
            "caller %s",
            name, place_of(lr).text);
    o2n_gate_log_backtrace(O2N_LOG_ERROR, fp);
    end_game(O2N_STOP_UNIMPLEMENTED, 1u, idx, lr, name);
}

/* --- nv ------------------------------------------------------------------------- */

static void hk_initialize_graphics(void *mem, size_t size) {
    FIRST_CALL(H_INIT_GRAPHICS);
    __atomic_store_n(&g_nv_initialized, true, __ATOMIC_RELEASE);
    const char *state = "no graphics since boot (the reason is above), so every call will fail";
    if (g_o2n_gfx.ready)
        state = "graphics use the Switch 1's nv service, which is open from boot on";
    O2N_INFO("nv::InitializeGraphics(0x%lx, 0x%lx): %s", FN(mem), size, state);
}

/* The SDK ends the game when its graphics are not set up; so does this. */
static void hk_nv_init_check(void) {
    FIRST_CALL(H_NV_INIT_CHECK);
    const char *why = NULL;
    if (!__atomic_load_n(&g_nv_initialized, __ATOMIC_ACQUIRE))
        why = "the game has not called nv::InitializeGraphics";
    else if (!g_o2n_gfx.ready)
        why = "graphics failed to start at boot (the reason is further up)";
    if (!why)
        return;
    const uint64_t from = FN(__builtin_return_address(0));
    O2N_ERR("nv::InitCheck, called at %s: %s; with the SDK's own the game would end here, so it "
            "does",
            place_of(from).text, why);
    o2n_gate_log_backtrace(O2N_LOG_ERROR, FN(__builtin_frame_address(0)));
    end_game(O2N_STOP_BREAK, 0u, H_NV_INIT_CHECK, from, "nv::InitCheck");
}

/* (allocate, free, reallocate, user pointer): what the SDK's graphics would
   allocate with. The runtime's have memory of their own, so it is not kept. */
static void hk_set_graphics_allocator(void) {
    FIRST_CALL(H_SET_ALLOCATOR);
    O2N_INFO("nv::SetGraphicsAllocator: noted; nothing allocates with it yet");
}

/* --- NVN's functions by name ------------------------------------------------------ */

/* The number of the stub for a function the runtime lacks: the one the name
   had before, or a new one. O2N_NVN_STUBS: there is none left. */
static uint32_t stub_for(const char *name) {
    uint32_t i = 0;
    bool tell = false;
    word_lock_take(&g_nvn_lock);
    while (i < g_nvn_count && o2n_strcmp(g_nvn_names[i], name) != 0)
        i++;
    if (i == O2N_NVN_STUBS) {
        tell = !g_nvn_full_told;
        g_nvn_full_told = true;
    } else if (i == g_nvn_count) {
        o2n_strlcpy(g_nvn_names[i], name, NVN_NAME_MAX);
        g_nvn_count = i + 1u;
        o2n_log(O2N_LOG_DEBUG, "NVN: the game looked up %s, which the runtime lacks (stub %u)",
                name, i);
    }
    word_lock_drop(&g_nvn_lock);
    if (tell)
        O2N_ERR("NVN: the table of function names is full at %u; %s gets NULL",
                O2N_NVN_STUBS, name);
    return i;
}

static bool is_loader(const char *name) {
    return o2n_strcmp(name, "nvnDeviceGetProcAddress") == 0;
}

static void *nvn_proc(const char *name);

static void *hk_nvn_get_proc_address(const void *device, const char *name) {
    (void)device; /* the game has one */
    return name ? nvn_proc(name) : NULL;
}

static void *nvn_proc(const char *name) {
    void *const ours = o2n_nvn_lookup(name);
    if (ours) {
        __atomic_fetch_add(&g_nvn_found, 1u, __ATOMIC_RELAXED);
        return ours;
    }
    if (is_loader(name))
        return (void *)hk_nvn_get_proc_address;
    const size_t len = o2n_strlen(name);
    if (len - 1u >= NVN_NAME_MAX - 1u) { /* empty, or too long to keep */
        O2N_ERR("NVN: %u bytes are too many for a function's name; it gets none", (unsigned)len);
        return NULL;
    }
    const uint64_t stub = stub_for(name);
    if (stub == O2N_NVN_STUBS)
        return NULL;
    return (void *)((uintptr_t)o2n_nvn_missing_stubs + stub * O2N_NVN_STUB_BYTES);
}

/* Several names to a line. */
static void log_nvn_names(uint32_t count) {
    char line[160];
    size_t used = 0;
    for (uint32_t i = 0; i < count; i++) {
        const char *const name = g_nvn_names[i];
        const size_t len = o2n_strlen(name);
        line[used] = ' ';
        o2n_memcpy(&line[used + 1u], name, len + 1u); /* one always fits */
        used += 1u + len;
        if (i + 1u == count || used + 1u + o2n_strlen(g_nvn_names[i + 1u]) >= sizeof(line)) {
            O2N_INFO("NVN functions the game asked for:%s", line);
            used = 0;
        }
    }
}

/* From hook_asm.s: the stub of a name was called. */
_Noreturn void o2n_nvn_missing(uint32_t idx, uint64_t lr, uint64_t fp) {
    const uint32_t lacking = __atomic_load_n(&g_nvn_count, __ATOMIC_ACQUIRE);
    const char *const name = idx < lacking ? g_nvn_names[idx] : "?";
    O2N_ERR("NVN: %s was called by the game, but nobody has written it yet (of the NVN functions "
            "it looked up the runtime lacks %u and has %u); caller %s",
            name, lacking, __atomic_load_n(&g_nvn_found, __ATOMIC_RELAXED), place_of(lr).text);
    o2n_gate_log_backtrace(O2N_LOG_ERROR, fp);
    log_nvn_names(lacking);
    end_game(O2N_STOP_UNIMPLEMENTED, 2u, idx, lr, name);
}

/* --- the layer --------------------------------------------------------------------- */

static uint32_t open_layer(const char *for_whom) {
    const uint32_t rc = o2n_gfx_call(O2N_GFX_OP_OPEN_LAYER, 0, 0, O2N_GFX_OPEN_TIMEOUT_MS);
    if (rc)
        O2N_ERR("gfx: %s wanted the game layer, which did not open: 0x%x", for_whom, rc);
    return rc;
}

/* Black instead of whatever was on the screen, once: whichever the game calls
   first, nn::vi or NVN. */
static void show_black(const char *for_whom) {
    bool shown = false;
    if (!__atomic_compare_exchange_n(&g_black_shown, &shown, true, false, __ATOMIC_ACQ_REL,
                                     __ATOMIC_ACQUIRE) ||
        open_layer(for_whom))
        return;
    const uint32_t rc = o2n_gfx_call(O2N_GFX_OP_SHOW, 0 /* black */, 0, O2N_GFX_SHOW_TIMEOUT_MS);
    if (rc)
        O2N_ERR("gfx: the game layer did not show its first frame, for %s: 0x%x", for_whom, rc);
}

static void *hk_nvn_bootstrap_loader(const char *name) {
    FIRST_CALL(H_NVN_BOOTSTRAP);
    O2N_INFO("nvnBootstrapLoader: the game asks for %s", name ? name : "a function without a name");
    show_black("nvnBootstrapLoader");
    if (!name || name[0] != 'n' || name[1] != 'v' || name[2] != 'n')
        return NULL; /* not NVN's: no stub either, whose call would end the game */
    if (is_loader(name))
        return (void *)hk_nvn_get_proc_address;
    return nvn_proc(name);
}

/* --- nn::vi: the display ------------------------------------------------------------ */

static void hk_vi_initialize(void) {
    FIRST_CALL(H_VI_INITIALIZE);
    O2N_INFO("nn::vi::Initialize (users %u): nothing to open, boot did that",
             __atomic_add_fetch(&g_vi_users, 1u, __ATOMIC_RELAXED));
}

static void hk_vi_finalize(void) {
    FIRST_CALL(H_VI_FINALIZE);
    uint32_t users = __atomic_load_n(&g_vi_users, __ATOMIC_RELAXED);
    if (users)
        users = __atomic_sub_fetch(&g_vi_users, 1u, __ATOMIC_RELAXED);
    O2N_INFO("nn::vi::Finalize (users %u)", users);
}

static uint32_t hk_vi_open_default_display(void **out) {
    FIRST_CALL(H_VI_OPEN_DEFAULT_DISPLAY);
    if (!out)
        return RC_BAD_INPUT;
    if (!g_o2n_gfx.ready) {
        O2N_ERR("nn::vi::OpenDefaultDisplay: refused, as there are no graphics since boot");
        return RC_NOT_INITIALIZED;
    }
    *out = &g_display;
    __atomic_fetch_add(&g_display_opens, 1u, __ATOMIC_RELAXED);
    O2N_INFO("nn::vi::OpenDefaultDisplay: the game gets the display of this Switch 1 "
             "application");
    return 0;
}

static void hk_vi_close_display(void *display) {
    FIRST_CALL(H_VI_CLOSE_DISPLAY);
    if (display == &g_display && __atomic_load_n(&g_display_opens, __ATOMIC_RELAXED)) {
        __atomic_fetch_sub(&g_display_opens, 1u, __ATOMIC_RELAXED);
        O2N_INFO("nn::vi::CloseDisplay: the game is done with it; it stays open for the runtime");
    } else {
        O2N_ERR("nn::vi::CloseDisplay(0x%lx): that is not what OpenDefaultDisplay gave",
                FN(display));
    }
}

/* nn::vi::BufferMaxResolution: 0 is 1280x720, 1 is 1920x1080. */
static uint32_t hk_vi_buffer_max(uint32_t *out, const void *display) {
    static const char *const k_name[] = {"1280x720", "1920x1080"};
    static uint32_t told = UINT32_MAX;
    FIRST_CALL(H_VI_BUFFER_MAX);
    if (!out || display != &g_display)
        return out ? RC_VI_NO_DISPLAY : RC_BAD_INPUT;
    *out = o2n_ipc_docked() && g_o2n_gfx.docked_output == 1080u;
    if (__atomic_exchange_n(&told, *out, __ATOMIC_RELAXED) != *out)
        O2N_INFO("nn::vi::QueryDisplayBufferMaxResolution: %s (as large as what the runtime "
                 "presents)",
                 k_name[*out]);
    return 0;
}

bool g_o2n_gfx_vsync_game;

static uint32_t hk_vi_vsync_event(void *ev, const void *display) {
    FIRST_CALL(H_VI_VSYNC_EVENT);
    if (display != &g_display)
        return RC_VI_NO_DISPLAY_EVENT;
    const char *lacks = NULL;
    if (!ev)
        lacks = "no event";
    else if (!g_o2n_gfx_sdk.attach_event)
        lacks = "the game has no nn::os::AttachReadableHandleToSystemEvent";
    if (lacks) {
        O2N_ERR("nn::vi::GetDisplayVsyncEvent: %s", lacks);
        return RC_BAD_INPUT;
    }
    uint32_t handle = 0;
    __atomic_store_n(&g_o2n_gfx_vsync_game, true, __ATOMIC_RELEASE);
    const uint32_t rc = o2n_gfx_run(o2n_gfx_vsync_handle, &handle, O2N_GFX_OPEN_TIMEOUT_MS);
    if (rc) {
        O2N_ERR("nn::vi::GetDisplayVsyncEvent: vi gave no event: 0x%x", rc);
        return rc;
    }
    /* Not managed: the handle stays the runtime's. 1: a wait on it clears it. */
    void (*const attach)(void *event, uint32_t handle, bool managed, int clear_mode) =
        (void *)(uintptr_t)g_o2n_gfx_sdk.attach_event;
    attach(ev, handle, false, 1);
    O2N_INFO("nn::vi::GetDisplayVsyncEvent: the game gets the display's own");
    return 0;
}

static uint32_t hk_vi_hdr_status(bool *on, void *format, uint16_t *value, const void *display) {
    (void)display, (void)value, (void)format; /* read by nobody while HDR is off */
    if (!on)
        return RC_BAD_INPUT;
    *on = false;
    if (is_first(H_VI_HDR_STATUS))
        O2N_INFO("nn::vi::QueryDisplayHdrStatus: the answer is no HDR, as on every Switch 1");
    return 0;
}

static uint32_t hk_vi_vrr_supported(bool *out, const void *display) {
    (void)display;
    if (!out)
        return RC_BAD_INPUT;
    if (is_first(H_VI_VRR_SUPPORTED))
        O2N_INFO("nn::vi::QueryDisplayVrrSupported: the answer is no, as on every Switch 1");
    *out = false;
    return 0;
}

static void hk_vi_set_vrr(void *display, bool enable) {
    (void)display;
    NO_EFFECT(H_VI_SET_VRR, "SetDisplayVrrCapability(%d)", "VRR", enable);
}

/* --- nn::vi: the layer --------------------------------------------------------------- */

static uint32_t hk_vi_create_layer(void **out, void *display) {
    static const char k_me[] = "nn::vi::CreateLayer";
    FIRST_CALL(H_VI_CREATE_LAYER);
    if (!out || display != &g_display)
        return RC_BAD_INPUT;
    if (!g_o2n_gfx.ready)
        return RC_NOT_INITIALIZED;
    if (__atomic_exchange_n(&g_layer_taken, true, __ATOMIC_ACQ_REL)) {
        O2N_ERR("%s: refused, as the one layer of the application is taken", k_me);
        return RC_ONE_LAYER;
    }
    const uint32_t rc = open_layer(k_me);
    if (rc) {
        __atomic_store_n(&g_layer_taken, false, __ATOMIC_RELEASE);
        return rc;
    }
    O2N_INFO("%s: the game gets the layer of this Switch 1 application", k_me);
    show_black(k_me);
    *out = &g_layer;
    return 0;
}

static void hk_vi_destroy_layer(void *layer) {
    FIRST_CALL(H_VI_DESTROY_LAYER);
    if (layer == &g_layer) {
        __atomic_store_n(&g_layer_taken, false, __ATOMIC_RELEASE);
        O2N_INFO("nn::vi::DestroyLayer: the game may create it again; the window stays");
    } else {
        O2N_ERR("nn::vi::DestroyLayer(0x%lx): not a layer", FN(layer));
    }
}

static uint32_t hk_vi_get_native_window(void **out, void *layer) {
    FIRST_CALL(H_VI_GET_NATIVE_WINDOW);
    const bool ok = out && layer == &g_layer && __atomic_load_n(&g_layer_taken, __ATOMIC_ACQUIRE);
    if (!ok)
        return RC_BAD_INPUT;
    *out = g_o2n_gfx.window;
    O2N_INFO("nn::vi::GetNativeWindow: 0x%lx", FN(*out));
    return 0;
}

/* How often to present is the runtime's to say (fps_limit). */
static const char *whose(const void *layer) {
    return layer == &g_layer ? "the game's layer" : "another layer";
}

static uint32_t hk_vi_swap_ext(void *layer, int32_t a, int32_t b) {
    static uint32_t told;
    if (__atomic_fetch_add(&told, 1u, __ATOMIC_RELAXED) < 8u)
        O2N_INFO("nn::vi::SetLayerExtendedSwapInterval(%s, %d, %d): noted here only; when to "
                 "present is up to the runtime (fps_limit)",
                 whose(layer), a, b);
    return 0;
}

static void hk_vi_swap_ext_clear(void *layer) {
    if (is_first(H_VI_SWAP_EXT_CLEAR))
        O2N_INFO("nn::vi::ClearLayerExtendedSwapInterval(%s): noted here only; when to present is "
                 "up to the runtime (fps_limit)",
                 whose(layer));
}

static void hk_vi_hdr_extended(void *layer, uint16_t a, uint16_t b) {
    (void)layer;
    NO_EFFECT(H_VI_HDR_EXTENDED,
              "SetLayerNextHdrExtendedContentLuminanceRangeMetadata(%u, %u)", "HDR", a, b);
}

static void hk_vi_hdr_standard(void *layer, uint16_t a, uint16_t b) {
    (void)layer;
    NO_EFFECT(H_VI_HDR_STANDARD,
              "SetLayerNextHdrStandardContentLuminanceRangeMetadata(%u, %u)", "HDR", a, b);
}

static void hk_vi_hdr_gamut(void *layer, int gamut) {
    (void)layer;
    NO_EFFECT(H_VI_HDR_GAMUT, "SetLayerNextHdrContentGamutMetadata(%d)", "HDR", gamut);
}

static void hk_vi_hdr_gamut_clear(void *layer) {
    (void)layer;
    NO_EFFECT(H_VI_HDR_GAMUT_CLEAR, "ClearLayerNextHdrContentGamutMetadata", "HDR");
}

static void hk_vi_hdr_tone(void *layer, int mapping) {
    (void)layer;
    NO_EFFECT(H_VI_HDR_TONE, "SetLayerNextHdrToSdrToneMappingMetadata(%d)", "HDR", mapping);
}

static void hk_vi_hdr_tone_clear(void *layer) {
    (void)layer;
    NO_EFFECT(H_VI_HDR_TONE_CLEAR, "ClearLayerNextHdrToSdrToneMappingMetadata", "HDR");
}

/* --- the table ------------------------------------------------------------------------- */

/* Rows of the table by namespace: the rest of the mangled name, our function. */
#define VI(n, f) {"_ZN2nn2vi" n, FN(hk_vi_##f)}
#define STPL(n, f) {"_ZN2nn10streamplay" n, FN(o2n_s2_stpl_##f)}
#define HID(n, f) {"_ZN2nn3hid" n, FN(o2n_s2_##f)}
/* One the game never calls as far as is known: it stops with its name. */
#define NONE(n) {n, MISSING}

static const O2nHookDef k_hooks[] = {
    [H_INIT_GRAPHICS] = {"_ZN2nv18InitializeGraphicsEPvm", FN(hk_initialize_graphics)},
    [H_SET_ALLOCATOR] = {"_ZN2nv20SetGraphicsAllocatorEPFPvmmS0_EPFvS0_S0_EPFS0_S0_mS0_ES0_", FN(hk_set_graphics_allocator)},
    [H_NVN_BOOTSTRAP] = {"nvnBootstrapLoader", FN(hk_nvn_bootstrap_loader)},
    [H_VI_INITIALIZE] = VI("10InitializeEv", initialize),
    [H_VI_FINALIZE] = VI("8FinalizeEv", finalize),
    [H_VI_OPEN_DEFAULT_DISPLAY] = {"_ZN2nn2vi18OpenDefaultDisplayEPPNS0_7DisplayE", FN(hk_vi_open_default_display)},
    [H_VI_CLOSE_DISPLAY] = VI("12CloseDisplayEPNS0_7DisplayE", close_display),
    [H_VI_CREATE_LAYER] = {"_ZN2nn2vi11CreateLayerEPPNS0_5LayerEPNS0_7DisplayE", FN(hk_vi_create_layer)},
    [H_VI_DESTROY_LAYER] = VI("12DestroyLayerEPNS0_5LayerE", destroy_layer),
    [H_VI_GET_NATIVE_WINDOW] = {"_ZN2nn2vi15GetNativeWindowEPPvPNS0_5LayerE", FN(hk_vi_get_native_window)},
    [H_VI_SET_VRR] = VI("23SetDisplayVrrCapabilityEPNS0_7DisplayEb", set_vrr),
    [H_VI_HDR_EXTENDED] = {"_ZN2nn2vi52SetLayerNextHdrExtendedContentLuminanceRangeMetadataEPNS0_5LayerEtt", FN(hk_vi_hdr_extended)},
    [H_VI_HDR_STANDARD] = {"_ZN2nn2vi52SetLayerNextHdrStandardContentLuminanceRangeMetadataEPNS0_5LayerEtt", FN(hk_vi_hdr_standard)},
    [H_VI_HDR_GAMUT] = {"_ZN2nn2vi35SetLayerNextHdrContentGamutMetadataEPNS0_5LayerENS0_15HdrContentGamutE", FN(hk_vi_hdr_gamut)},
    [H_VI_HDR_GAMUT_CLEAR] = {"_ZN2nn2vi37ClearLayerNextHdrContentGamutMetadataEPNS0_5LayerE", FN(hk_vi_hdr_gamut_clear)},
    [H_VI_HDR_TONE] = {"_ZN2nn2vi39SetLayerNextHdrToSdrToneMappingMetadataEPNS0_5LayerENS0_14HdrToneMappingE", FN(hk_vi_hdr_tone)},
    [H_VI_HDR_TONE_CLEAR] = {"_ZN2nn2vi41ClearLayerNextHdrToSdrToneMappingMetadataEPNS0_5LayerE", FN(hk_vi_hdr_tone_clear)},
    [H_VI_SWAP_EXT_CLEAR] = {"_ZN2nn2vi30ClearLayerExtendedSwapIntervalEPNS0_5LayerE", FN(hk_vi_swap_ext_clear)},
    [H_VI_HDR_STATUS] = {"_ZN2nn2vi21QueryDisplayHdrStatusEPbPNS0_15HdrOutputFormatEPtPKNS0_7DisplayE", FN(hk_vi_hdr_status)},
    [H_VI_VRR_SUPPORTED] = {"_ZN2nn2vi24QueryDisplayVrrSupportedEPbPKNS0_7DisplayE", FN(hk_vi_vrr_supported)},
    [H_NV_INIT_CHECK] = {"_ZN2nv9InitCheckEv", FN(hk_nv_init_check)},
    [H_VI_BUFFER_MAX] = {"_ZN2nn2vi31QueryDisplayBufferMaxResolutionEPNS0_19BufferMaxResolutionEPKNS0_7DisplayE", FN(hk_vi_buffer_max)},
    [H_VI_SWAP_EXT] = {"_ZN2nn2vi28SetLayerExtendedSwapIntervalEPNS0_5LayerEii", FN(hk_vi_swap_ext)},
    [H_VI_VSYNC_EVENT] = {"_ZN2nn2vi20GetDisplayVsyncEventEPNS_2os15SystemEventTypeEPNS0_7DisplayE", FN(hk_vi_vsync_event)},

    {"_ZN2nn10streamplay21GetRequiredMemorySizeENS0_14StreamPlayTypeENS0_13StreamingModeEi", FN(o2n_s2_stpl_memory_size)},
    {"_ZN2nn10streamplay10InitializeENS0_14StreamPlayTypeENS0_13StreamingModeEPvm", FN(o2n_s2_stpl_initialize)},
    STPL("8FinalizeEv", finalize),
    STPL("24CreateIndividualDisplaysEi", create_displays),
    STPL("21GetNativeWindowHandleENS0_7GuestIdE", native_window),
    {"_ZN2nn10streamplay18GetConnectionStateEPNS0_15ConnectionStateE", FN(o2n_s2_stpl_connection_state)},
    {"_ZN2nn10streamplay29SetSupportedGuestNpadStyleSetENS_4util10BitFlagSetILi32ENS_3hid12NpadStyleTagEEE", FN(o2n_s2_stpl_set_styles)},
    {"_ZN2nn10streamplay23SetGuestNpadJoyHoldTypeENS_3hid15NpadJoyHoldTypeE", FN(o2n_s2_stpl_set_hold)},
    {"_ZN2nn10streamplay25SetSupportedHidFeatureSetENS_4util10BitFlagSetILi32ENS0_13HidFeatureTagEEE", FN(o2n_s2_stpl_set_features)},
    STPL("19GetGuestPadStyleSetERKNS0_10GuestPadIdE", pad_styles),
    {"_ZN2nn10streamplay17GetGuestPadStatesEPNS0_13GuestPadStateINS_3hid16NpadFullKeyStateEEEiRKNS0_10GuestPadIdE", FN(o2n_s2_stpl_pad_states)},
    {"_ZN2nn10streamplay17GetGuestPadStatesEPNS0_13GuestPadStateINS_3hid17NpadHandheldStateEEEiRKNS0_10GuestPadIdE", FN(o2n_s2_stpl_pad_states)},
    {"_ZN2nn10streamplay31OpenSessionWithMatchmakeSupportEPNS0_11SessionInfoERKNS0_15MatchmakeConfigE", FN(o2n_s2_stpl_open_matchmake)},
    STPL("12CloseSessionEv", close_session),
    STPL("23GetGuestNpadJoyHoldTypeEv", guest_hold),
    NONE("_ZN2nn10streamplay14StartStreamingEv"),
    NONE("_ZN2nn10streamplay13GetGuestNsaIdEPNS_7account23NetworkServiceAccountIdENS0_7GuestIdE"),
    NONE("_ZN2nn10streamplay16GetGuestNicknameEPNS_7account8NicknameENS0_7GuestIdE"),
    NONE("_ZN2nn10streamplay21WriteGuestAudioStreamENS0_7GuestIdEPKvi"),
    NONE("_ZN2nn10streamplay30GetConnectionStateChangedEventEv"),

    HID("14InitializeJcmsEPvm", jcms_initialize),
    HID("12FinalizeJcmsEv", jcms_finalize),
    HID("13GetJcmsHandleERKjRKNS0_8JcmsTypeE", jcms_handle),
    HID("9StartJcmsERKNS0_10JcmsHandleE", jcms_start),
    HID("12GetJcmsStateEPNS0_9JcmsStateERKNS0_10JcmsHandleE", jcms_state),
    HID("13GetJcmsStatesEPNS0_9JcmsStateEiRKNS0_10JcmsHandleE", jcms_states),
    HID("8StopJcmsERKNS0_10JcmsHandleE", jcms_stop),
    HID("16InitializeNmouseEPvmii", nmouse_initialize),
    HID("14FinalizeNmouseEv", nmouse_finalize),
    {"_ZN2nn3hid26SetMergedNmouseSourceTypesENS_4util10BitFlagSetILi32ENS0_10NmouseTypeEEE", FN(o2n_s2_nmouse_sources)},
    HID("21GetMergedNmouseHandleEPNS0_12NmouseHandleE", nmouse_merged),
    HID("16GetNmouseHandlesEPNS0_12NmouseHandleEij", nmouse_handles),
    {"_ZN2nn3hid16GetNmouseTypeSetEPNS_4util10BitFlagSetILi32ENS0_10NmouseTypeEEENS0_12NmouseHandleE", FN(o2n_s2_nmouse_types)},
    {"_ZN2nn3hid15GetNmouseStatesEPiPNS0_11NmouseStateEiNS0_12NmouseHandleE", FN(o2n_s2_nmouse_states)},
    {"_ZN2nn3hid32SetNmouseButtonConfigJoyLeftJcmsERKNS0_29NmouseButtonConfigJoyLeftJcmsE", FN(o2n_s2_nmouse_config)},
    {"_ZN2nn3hid33SetNmouseButtonConfigJoyRightJcmsERKNS0_30NmouseButtonConfigJoyRightJcmsE", FN(o2n_s2_nmouse_config)},
    {O2N_S2_PAD_JOY_DUAL, FN(o2n_s2_npad_joy_dual)},

    {"_ZN2nn4nifm24GetCurrentNetworkProfileEPNS0_20NetworkProfileDataV2E", FN(o2n_s2_nifm_current_profile)},
    {O2N_S2_EV_NIFM_AVAILABLE, FN(o2n_s2_nifm_available)},
    {O2N_S2_EV_NIFM_ADDRESS, FN(o2n_s2_nifm_address)},
    {O2N_S2_EV_NTC_RESULT, FN(o2n_s2_ntc_result)},
    {O2N_S2_EV_BCAT_RESULT, FN(o2n_s2_bcat_result)},
    {O2N_S2_EV_USER_TIME, FN(o2n_s2_user_time)},
    {O2N_S2_EV_NET_TIME, FN(o2n_s2_net_time)},
    {O2N_S2_EV_NET_NOW, FN(o2n_s2_net_now)},
    /* Mystery Gift from the user's own gift files (s2only.c): installed by
       boot.c only while Online events is on and gifts were read at boot. */
    {O2N_S2_GIFT_MOUNT, FN(o2n_s2_gift_mount)},
    {O2N_S2_GIFT_UNMOUNT, FN(o2n_s2_gift_unmount)},
    {O2N_S2_GIFT_DIR_NEW, FN(o2n_s2_gift_dir_new)},
    {O2N_S2_GIFT_DIR_END, FN(o2n_s2_gift_dir_end)},
    {O2N_S2_GIFT_DIR_OPEN, FN(o2n_s2_gift_dir_open)},
    {O2N_S2_GIFT_DIR_READ, FN(o2n_s2_gift_dir_read)},
    {O2N_S2_GIFT_FILE_NEW, FN(o2n_s2_gift_file_new)},
    {O2N_S2_GIFT_FILE_END, FN(o2n_s2_gift_file_end)},
    {O2N_S2_GIFT_FILE_OPEN, FN(o2n_s2_gift_file_open)},
    {O2N_S2_GIFT_FILE_OPEN_PATH, FN(o2n_s2_gift_file_open_path)},
    {O2N_S2_GIFT_FILE_READ, FN(o2n_s2_gift_file_read)},
    {O2N_S2_GIFT_FILE_SIZE, FN(o2n_s2_gift_file_size)},

    NONE("_ZN2nn5codec5video10InitializeEv"),
    NONE("_ZN2nn5codec5video8FinalizeEv"),
    {"_ZN2nn5codec31CalculateDecoderImagePoolBufferEPmS1_RKNS0_27VideoDecoderImagePreferenceEj", MISSING},
    {"_ZN2nn5codec31CalculateEncoderImagePoolBufferEPmS1_RKNS0_27VideoEncoderImagePreferenceEj", MISSING},
    NONE("_ZN2nn5codec24FinalizeDecoderImagePoolEPNS0_25VideoDecoderImagePoolTypeE"),
    NONE("_ZN2nn5codec24FinalizeEncoderImagePoolEPNS0_25VideoEncoderImagePoolTypeE"),
    {"_ZN2nn5codec26InitializeDecoderImagePoolEPNS0_25VideoDecoderImagePoolTypeEPvmRKNS0_27VideoDecoderImagePreferenceEjNS0_9CodecModeE", MISSING},
    {"_ZN2nn5codec26InitializeEncoderImagePoolEPNS0_25VideoEncoderImagePoolTypeEPvmRKNS0_27VideoEncoderImagePreferenceEj", MISSING},
    {"_ZN2nn5codec26ReadDecoderOutputImageNv12EPKNS0_25VideoDecoderImagePoolTypeEjttttPvmmS4_mm", MISSING},
    {"_ZN2nn5codec26ReadDecoderOutputImageRgbaEPKNS0_25VideoDecoderImagePoolTypeEjttttPvmm", MISSING},
    {"_ZN2nn5codec26WriteEncoderInputImageNv12EPKNS0_25VideoEncoderImagePoolTypeEjPKvmmS5_mmtttt", MISSING},
    NONE("_Z24nvnNativeImageInitializeP14NVNnativeImagePK21NVNnativeImageBuilder"),
    NONE("_Z22nvnNativeImageFinalizeP14NVNnativeImage"),
    NONE("_Z35nvnTextureInitializeFromNativeImageP10NVNtextureP14NVNnativeImage"),
};

O2nGfxSdk g_o2n_gfx_sdk = {.hooks = k_hooks, .hook_count = O2N_ARRAY_SIZE(k_hooks)};

_Static_assert(O2N_ARRAY_SIZE(k_hooks) <= O2N_HOOK_TABLE_MAX, "hook table");
