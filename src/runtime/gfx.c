/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include <limits.h>
#include <switch/types.h>
#include <switch/result.h>
#include <switch/kernel/svc.h>
#include <switch/arm/counter.h>

#include "o2n/gate.h"
#include "o2n/gfx.h"
#include "o2n/ipc.h"
#include "o2n/log.h"
#include "o2n/s2only.h"
#include "o2n/util.h"

/* Results the game gets from the calls below. */
#define RC_TIMED_OUT MAKERESULT(Module_Kernel, KernelError_TimedOut)
#define RC_ONE_LAYER MAKERESULT(Module_Libnx, LibnxError_AlreadyInitialized)
#define RC_NOT_INITIALIZED MAKERESULT(Module_Libnx, LibnxError_NotInitialized)
#define RC_BAD_INPUT MAKERESULT(Module_Libnx, LibnxError_BadInput)

#define CALL_SPIN_NS 20000ull
#define SLOW_CALL_MS 100u
#define SLOW_CALL_LINES 32u
#define NVN_NAME_MAX 64u

#define FN(f) ((uint64_t)(uintptr_t)(f))
#define MISSING FN(o2n_hook_missing_entry)

enum {
    MB_IDLE = 0,
    MB_REQUEST = 1,
    MB_DONE = 2
};

/* One request at a time from a game thread to the service thread. lock: held
   by the caller for the whole call; state: MB_*, and what both sleep on. */
typedef struct {
    uint32_t lock, state;
    uint32_t op, result;
    uint64_t arg[2];
    uint32_t seq; /* counts the requests */
} Mailbox;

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

typedef struct {
    uint32_t magic;
} Handle_;

typedef void (*AttachEventFn)(void *ev, uint32_t handle, bool managed, int clear_mode);

O2nGfxRuntime g_o2n_gfx;

static bool g_stuck;
static _Alignas(64) Mailbox g_mb;
static _Alignas(64) uint32_t g_bell;
static bool g_own_prio;
static uint64_t g_own_kept;
static uint64_t g_called[(O2N_HOOK_TABLE_MAX + 63u) / 64u];
static bool g_hook_colour_shown;

static struct {
    void *(*alloc)(size_t size, size_t align, void *user);
    void (*free)(void *p, void *user);
    void *(*realloc)(void *p, size_t size, void *user);
    void *user;
} g_allocator;

static bool g_nv_initialized;
static char g_nvn_names[O2N_NVN_STUBS][NVN_NAME_MAX];
static uint32_t g_nvn_count;
static uint32_t g_nvn_lock;
static bool g_nvn_full_logged;
static uint32_t g_nvn_real;

static Handle_ g_display = {0x4F32444Fu};
static Handle_ g_layer = {0x4F32434Cu};
static uint32_t g_vi_users;
static uint32_t g_display_opens;
static bool g_layer_taken;
static uint64_t g_attach_event;

static void wait_while(uint32_t *addr, uint32_t value) {
    (void)svcWaitForAddress(addr, ArbitrationType_WaitIfEqual, (s32)value, -1);
}

static void wake(uint32_t *addr, s32 count) {
    (void)svcSignalToAddress(addr, SignalType_Signal, 0, count);
}

static void lock(uint32_t *l) {
    for (;;) {
        uint32_t exp = 0u;
        if (__atomic_compare_exchange_n(l, &exp, 1u, false,
                                        __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
            return;
        wait_while(l, 1u);
    }
}

static bool stuck(void) {
    return __atomic_load_n(&g_stuck, __ATOMIC_ACQUIRE);
}

static int32_t wait_floor(void) {
    return g_o2n_gate.main_prio > 1 ? g_o2n_gate.main_prio - 1 : INT32_MAX;
}

static int32_t boost_caller(void) {
    static bool told = false;
    s32 prio = 0;
    if (R_FAILED(svcGetThreadPriority(&prio, CUR_THREAD_HANDLE)) || prio <= 0)
        return -1;
    int32_t to = prio - 1;
    if (g_own_prio && o2n_gate_own_priority(NULL) >= 0) {
        int32_t fl = wait_floor();
        if (fl < to)
            to = fl;
    }
    Result rc = svcSetThreadPriority(CUR_THREAD_HANDLE, (u32)to);
    if (R_FAILED(rc)) {
        if (!__atomic_exchange_n(&told, true, __ATOMIC_RELAXED)) {
            O2N_INFO("gfx: a caller waiting for the service thread keeps priority %d "
                     "(raising it failed: 0x%x)", prio, rc);
        }
        return -1;
    }
    return prio;
}

static int32_t boost_low(void) {
    if (!g_own_prio)
        return -1;
    int32_t own = o2n_gate_own_priority(NULL);
    if (own > g_o2n_gate.main_prio + 1)
        return boost_caller();
    return -1;
}

static void unboost_caller(int32_t prio) {
    if (g_own_prio && prio >= 0) {
        uint64_t tid = 0;
        int32_t own = o2n_gate_own_priority(&tid);
        if (own >= 0) {
            if (prio != own) {
                uint64_t n = __atomic_add_fetch(&g_own_kept, 1u, __ATOMIC_RELAXED);
                if (n <= 4u || (n & (n - 1u)) == 0u) {
                    O2N_INFO("gfx: thread %lu waited for the service thread at an inherited priority "
                             "(%d, its own is %d): its own is put back (%lu times so far, all threads)",
                             (unsigned long)tid, prio, own, (unsigned long)n);
                }
            }
            for (int i = 0; i < 4; i++) {
                (void)svcSetThreadPriority(CUR_THREAD_HANDLE, (u32)own);
                int32_t again = o2n_gate_own_priority(NULL);
                if (again == own || again < 0)
                    break;
                own = again;
            }
            return;
        }
    }
    if (prio >= 0) {
        s32 now = 0;
        if (R_SUCCEEDED(svcGetThreadPriority(&now, CUR_THREAD_HANDLE)) &&
            (now == prio - 1 || (g_own_prio && now == wait_floor()))) {
            (void)svcSetThreadPriority(CUR_THREAD_HANDLE, (u32)prio);
        }
    }
}

void o2n_gfx_set_caller_priority(bool own) {
    g_own_prio = own;
}

int32_t o2n_gfx_boost(void) {
    return boost_caller();
}

void o2n_gfx_unboost(int32_t prio) {
    unboost_caller(prio);
}

static bool lock_mailbox(uint32_t *l, int32_t *boosted) {
    for (;;) {
        if (stuck())
            return false;
        uint32_t exp = 0u;
        if (__atomic_compare_exchange_n(l, &exp, 1u, false,
                                        __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
            return true;
        if (*boosted < 0)
            *boosted = boost_caller();
        wait_while(l, 1u);
    }
}

static void unlock(uint32_t *l) {
    __atomic_store_n(l, 0u, __ATOMIC_RELEASE);
    wake(l, 1);
}

static void ring_bell(void) {
    __atomic_fetch_add(&g_bell, 1u, __ATOMIC_SEQ_CST);
    wake(&g_bell, -1);
}

void o2n_gfx_kick(void) {
    ring_bell();
}

uint32_t o2n_gfx_bell(void) {
    return __atomic_load_n(&g_bell, __ATOMIC_SEQ_CST);
}

bool o2n_gfx_wait_bell(uint32_t seen, uint64_t timeout_ns) {
    if (__atomic_load_n(&g_bell, __ATOMIC_SEQ_CST) != seen)
        return true;
    s64 ns = (timeout_ns == UINT64_MAX) ? -1 : (s64)timeout_ns;
    Result rc = svcWaitForAddress(&g_bell, ArbitrationType_WaitIfEqual, (s32)seen, ns);
    return rc != RC_TIMED_OUT;
}

static void note_slow_call(uint32_t op, u64 t0, u64 t_locked, u64 t_done, int32_t boosted) {
    static uint32_t lines = 0;
    u64 total = armTicksToNs(t_done - t0) / 1000000ull;
    if (total < SLOW_CALL_MS)
        return;
    if (__atomic_fetch_add(&lines, 1u, __ATOMIC_RELAXED) >= SLOW_CALL_LINES)
        return;
    u64 tid = 0;
    s32 prio = 0;
    (void)svcGetThreadId(&tid, CUR_THREAD_HANDLE);
    (void)svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    O2N_INFO("gfx: a service call took %lu ms: %lu ms waiting for the mailbox, %lu ms for the answer "
             "(operation %u, thread %lu, priority %d%s)",
             (unsigned long)total,
             (unsigned long)(armTicksToNs(t_locked - t0) / 1000000ull),
             (unsigned long)(armTicksToNs(t_done - t_locked) / 1000000ull),
             op, (unsigned long)tid, prio,
             boosted >= 0 ? ", raised one step while waiting" : "");
}

/* The deadline passed: the service thread hangs. Nobody waits for it again,
   and those asleep on the mailbox are let go. */
static uint32_t call_gave_up(uint32_t op, uint32_t timeout_ms, int32_t boosted) {
    unboost_caller(boosted);
    __atomic_store_n(&g_stuck, true, __ATOMIC_RELEASE);
    wake(&g_mb.lock, -1);
    const uint32_t shown = __atomic_load_n(&g_o2n_gfx.frames, __ATOMIC_RELAXED);
    O2N_ERR("gfx: operation %u did not finish in %u ms (%u frames presented so far); "
            "presenting is stuck, later graphics service calls fail",
            op, timeout_ms, shown);
    return RC_TIMED_OUT;
}

uint32_t o2n_gfx_call(uint32_t op, uint64_t arg0, uint64_t arg1, uint32_t timeout_ms) {
    if (!__atomic_load_n(&g_o2n_gfx.ready, __ATOMIC_ACQUIRE))
        return RC_NOT_INITIALIZED;
    const u64 t0 = armGetSystemTick();
    int32_t boosted = boost_low();
    const bool mine = lock_mailbox(&g_mb.lock, &boosted);
    if (!mine) {
        unboost_caller(boosted);
        return RC_TIMED_OUT;
    }

    g_mb.seq++;
    g_mb.arg[1] = arg1;
    g_mb.arg[0] = arg0;
    g_mb.op = op;
    __atomic_store_n(&g_mb.state, MB_REQUEST, __ATOMIC_RELEASE);
    ring_bell();

    /* Most answers come within the first microseconds; after those, sleep. */
    const u64 posted = armGetSystemTick();
    const u64 deadline = posted + armNsToTicks((u64)timeout_ms * 1000000ull);
    const u64 spin_end = posted + armNsToTicks(CALL_SPIN_NS);
    bool may_sleep = boosted >= 0;
    uint32_t s;
    while ((s = __atomic_load_n(&g_mb.state, __ATOMIC_ACQUIRE)) != MB_DONE) {
        const u64 t = armGetSystemTick();
        if (t >= deadline)
            return call_gave_up(op, timeout_ms, boosted);
        if (t < spin_end) {
            __asm__ volatile("yield");
        } else {
            if (!may_sleep)
                boosted = boost_caller();
            may_sleep = true;
            (void)svcWaitForAddress(&g_mb.state, ArbitrationType_WaitIfEqual, (s32)s,
                                    (s64)armTicksToNs(deadline - t));
        }
    }

    /* A priority of our own goes back only once the mailbox is free. */
    const bool own = g_own_prio;
    if (!own)
        unboost_caller(boosted);
    const uint32_t answer = g_mb.result;
    __atomic_store_n(&g_mb.state, MB_IDLE, __ATOMIC_RELAXED);
    unlock(&g_mb.lock);
    if (own)
        unboost_caller(boosted);
    note_slow_call(op, t0, posted, armGetSystemTick(), boosted);
    return answer;
}

bool o2n_gfx_stuck(void) {
    return stuck();
}

bool o2n_gfx_busy(uint32_t *op) {
    *op = __atomic_load_n(&g_mb.op, __ATOMIC_RELAXED);
    return stuck() || __atomic_load_n(&g_mb.lock, __ATOMIC_ACQUIRE) != 0u ||
           o2n_nvn_post_busy();
}

uint32_t o2n_gfx_run(O2nGfxFn fn, void *ctx, uint32_t timeout_ms) {
    return o2n_gfx_call(O2N_GFX_OP_RUN, (uint64_t)(uintptr_t)fn,
                        (uint64_t)(uintptr_t)ctx, timeout_ms);
}

uint32_t o2n_gfx_peek(uint64_t arg[2], uint32_t *seq) {
    const uint32_t state = __atomic_load_n(&g_mb.state, __ATOMIC_ACQUIRE);
    if (state == MB_REQUEST) {
        *seq = g_mb.seq;
        o2n_memcpy(arg, g_mb.arg, sizeof(g_mb.arg));
        return g_mb.op;
    }
    return O2N_GFX_OP_NONE;
}

void o2n_gfx_serve_done(uint32_t result) {
    Mailbox *mb = &g_mb;
    mb->result = result;
    __atomic_store_n(&mb->state, MB_DONE, __ATOMIC_RELEASE);
    wake(&mb->state, -1);
}

static bool first_call(uint32_t idx) {
    uint64_t bit = 1ull << (idx % 64u);
    return (__atomic_fetch_or(&g_called[idx / 64u], bit, __ATOMIC_RELAXED) & bit) == 0u;
}

static void note_first(uint32_t idx, uint64_t fp) {
    const O2nHookDef *hook = &g_o2n_gfx_hooks[idx];
    O2N_INFO("gfx: first call of %s; backtrace:", hook->name);
    o2n_gate_log_backtrace(O2N_LOG_INFO, fp);
}

#define FIRST_CALL(idx) \
    do { if (first_call(idx)) note_first((idx), (uint64_t)(uintptr_t)__builtin_frame_address(0)); } while (0)

static uint32_t open_layer(const char *from) {
    uint32_t rc = o2n_gfx_call(O2N_GFX_OP_OPEN_LAYER, 0u, 0u, O2N_GFX_OPEN_TIMEOUT_MS);
    if (rc != 0u)
        O2N_ERR("gfx: opening the game layer (for %s): 0x%x", from, rc);
    return rc;
}

static void show_hook_colour(const char *from) {
    bool exp = false;
    if (!__atomic_compare_exchange_n(&g_hook_colour_shown, &exp, true, false,
                                     __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        return;
    if (open_layer(from) != 0u)
        return;
    uint32_t rc = o2n_gfx_call(O2N_GFX_OP_SHOW, 0x000000u, 0u, O2N_GFX_SHOW_TIMEOUT_MS);
    if (rc != 0u)
        O2N_ERR("gfx: first frame on the game layer (from %s): 0x%x", from, rc);
}

static void hk_initialize_graphics(void *mem, size_t size) {
    FIRST_CALL(H_INIT_GRAPHICS);
    __atomic_store_n(&g_nv_initialized, true, __ATOMIC_RELEASE);
    O2N_INFO("nv::InitializeGraphics(0x%lx, 0x%lx): %s",
             (unsigned long)(uintptr_t)mem, (unsigned long)size,
             g_o2n_gfx.ready
                 ? "graphics run on the Switch 1 nv service, open since boot"
                 : "graphics did NOT start at boot (see above); calls will fail");
}

/* The SDK ends the game when its graphics are not set up; so does this. */
static void hk_nv_init_check(void) {
    FIRST_CALL(H_NV_INIT_CHECK);
    const bool init = __atomic_load_n(&g_nv_initialized, __ATOMIC_ACQUIRE);
    if (init && g_o2n_gfx.ready)
        return;
    const uint64_t fp = (uint64_t)(uintptr_t)__builtin_frame_address(0);
    const uint64_t lr = (uint64_t)(uintptr_t)__builtin_return_address(0);
    const char *why = init ? "the runtime's graphics did not start at boot (see above)"
                           : "the game has not called nv::InitializeGraphics";
    char caller[48];
    o2n_gate_describe(lr, caller, sizeof(caller));
    O2N_ERR("nv::InitCheck from %s: %s; the SDK stops the game here, and so does the runtime",
            caller, why);
    o2n_gate_log_backtrace(O2N_LOG_ERROR, fp);
    o2n_gate_stop_what(O2N_STOP_BREAK, 0u, H_NV_INIT_CHECK, lr, "nv::InitCheck");
    o2n_gate_park();
}

static void hk_set_graphics_allocator(void *(*alloc)(size_t, size_t, void *),
                                      void (*release)(void *, void *),
                                      void *(*resize)(void *, size_t, void *),
                                      void *user) {
    FIRST_CALL(H_SET_ALLOCATOR);
    g_allocator.user = user;
    g_allocator.realloc = resize;
    g_allocator.free = release;
    g_allocator.alloc = alloc;
    O2N_INFO("nv::SetGraphicsAllocator: recorded (not used yet)");
}

static void *nvn_proc(const char *name);

static void *hk_nvn_get_proc_address(const void *device, const char *name) {
    (void)device;
    return name ? nvn_proc(name) : NULL;
}

/* The number of the stub for a function the runtime lacks: the one the name
   had before, or a new one. O2N_NVN_STUBS: there is none left. */
static uint32_t stub_for(const char *name) {
    uint32_t i = 0;
    bool tell = false;
    lock(&g_nvn_lock);
    while (i < g_nvn_count && o2n_strcmp(g_nvn_names[i], name) != 0)
        i++;
    if (i == O2N_NVN_STUBS) {
        tell = !g_nvn_full_logged;
        g_nvn_full_logged = true;
    } else if (i == g_nvn_count) {
        o2n_strlcpy(g_nvn_names[i], name, NVN_NAME_MAX);
        g_nvn_count = i + 1u;
        O2N_DEBUG("NVN: %s -> stub %u", name, i);
    }
    unlock(&g_nvn_lock);
    if (tell)
        O2N_ERR("NVN: more than %u function names; %s gets NULL", O2N_NVN_STUBS, name);
    return i;
}

static void *nvn_proc(const char *name) {
    void *fn = o2n_nvn_lookup(name);
    if (fn) {
        __atomic_fetch_add(&g_nvn_real, 1u, __ATOMIC_RELAXED);
        return fn;
    }
    if (o2n_strcmp(name, "nvnDeviceGetProcAddress") == 0)
        return (void *)(uintptr_t)&hk_nvn_get_proc_address;
    const size_t len = o2n_strlen(name);
    if (len - 1u >= NVN_NAME_MAX - 1u) { /* empty, or too long to keep */
        O2N_ERR("NVN: refusing a function name of %u bytes", (unsigned)len);
        return NULL;
    }
    const uint64_t stub = stub_for(name);
    if (stub == O2N_NVN_STUBS)
        return NULL;
    return (void *)((uintptr_t)o2n_nvn_missing_stubs + stub * O2N_NVN_STUB_BYTES);
}

static void *hk_nvn_bootstrap_loader(const char *name) {
    FIRST_CALL(H_NVN_BOOTSTRAP);
    const char *shown = name ? name : "(null)";
    O2N_INFO("nvnBootstrapLoader(\"%.63s\")", shown);
    show_hook_colour("nvnBootstrapLoader");
    void *fn = NULL;
    if (name && o2n_strcmp(name, "nvnDeviceGetProcAddress") == 0)
        fn = (void *)(uintptr_t)&hk_nvn_get_proc_address;
    else if (name && o2n_strncmp(name, "nvn", 3) == 0)
        fn = nvn_proc(name);
    return fn;
}

_Noreturn void o2n_nvn_missing(uint32_t idx, uint64_t lr, uint64_t fp) {
    uint32_t count = __atomic_load_n(&g_nvn_count, __ATOMIC_ACQUIRE);
    const char *name = idx < count ? g_nvn_names[idx] : "?";
    char where[48];
    o2n_gate_describe(lr, where, sizeof(where));
    O2N_ERR("NVN: the game called %s, which is not implemented yet "
            "(it looked up %u NVN functions the runtime does not have, and got %u implemented ones); "
            "called from %s",
            name, count, __atomic_load_n(&g_nvn_real, __ATOMIC_RELAXED), where);
    o2n_gate_log_backtrace(O2N_LOG_ERROR, fp);

    char line[160];
    size_t len = 0;
    line[0] = '\0';
    for (uint32_t i = 0; i < count; i++) {
        size_t nl = o2n_strlen(g_nvn_names[i]);
        if (len > 0u && len + 1u + nl >= sizeof(line)) {
            O2N_INFO("NVN looked up:%s", line);
            len = 0;
            line[0] = '\0';
        }
        int w = o2n_snprintf(line + len, sizeof(line) - len, " %s", g_nvn_names[i]);
        if (w > 0)
            len += (size_t)w;
    }
    if (len > 0u)
        O2N_INFO("NVN looked up:%s", line);
    o2n_gate_stop_what(O2N_STOP_UNIMPLEMENTED, 2u, idx, lr, name);
    o2n_gate_park();
}

static void hk_vi_initialize(void) {
    FIRST_CALL(H_VI_INITIALIZE);
    uint32_t n = __atomic_add_fetch(&g_vi_users, 1u, __ATOMIC_RELAXED);
    O2N_INFO("nn::vi::Initialize (users %u): the vi session is open since boot", n);
}

static void hk_vi_finalize(void) {
    FIRST_CALL(H_VI_FINALIZE);
    uint32_t n = 0u;
    if (__atomic_load_n(&g_vi_users, __ATOMIC_RELAXED) != 0u)
        n = __atomic_sub_fetch(&g_vi_users, 1u, __ATOMIC_RELAXED);
    O2N_INFO("nn::vi::Finalize (users %u)", n);
}

static uint32_t hk_vi_open_default_display(void **out) {
    FIRST_CALL(H_VI_OPEN_DEFAULT_DISPLAY);
    if (out && g_o2n_gfx.ready) {
        __atomic_fetch_add(&g_display_opens, 1u, __ATOMIC_RELAXED);
        *out = &g_display;
        O2N_INFO("nn::vi::OpenDefaultDisplay: the application's Switch 1 display");
        return 0u;
    }
    if (out)
        O2N_ERR("nn::vi::OpenDefaultDisplay: graphics did not start at boot");
    return out ? RC_NOT_INITIALIZED : RC_BAD_INPUT;
}

static uint32_t hk_vi_buffer_max(uint32_t *out, const void *display) {
    static uint32_t last = ~0u;
    FIRST_CALL(H_VI_BUFFER_MAX);
    if (!out)
        return RC_BAD_INPUT;
    if (display != &g_display)
        return 0x272u;
    bool big = (o2n_ipc_operation_mode() == 1 && g_o2n_gfx.docked_output == 1080u);
    uint32_t v = big ? 1u : 0u;
    if (__atomic_exchange_n(&last, v, __ATOMIC_RELAXED) != v) {
        O2N_INFO("nn::vi::QueryDisplayBufferMaxResolution: %s (the picture the runtime presents)",
                 big ? "1920x1080" : "1280x720");
    }
    *out = v;
    return 0u;
}

void o2n_gfx_set_attach_event(uint64_t fn) {
    g_attach_event = fn;
}

static uint32_t hk_vi_vsync_event(void *ev, const void *display) {
    FIRST_CALL(H_VI_VSYNC_EVENT);
    if (display != &g_display)
        return 0xc72u;
    const AttachEventFn attach = (AttachEventFn)(uintptr_t)g_attach_event;
    if (!ev || !attach) {
        const char *lacks = "no event";
        if (ev)
            lacks = "the game has no nn::os::AttachReadableHandleToSystemEvent";
        O2N_ERR("nn::vi::GetDisplayVsyncEvent: %s", lacks);
        return RC_BAD_INPUT;
    }
    uint32_t handle = 0u;
    const uint32_t rc = o2n_gfx_run(o2n_gfx_vsync_handle, &handle, O2N_GFX_OPEN_TIMEOUT_MS);
    if (rc == 0u) {
        attach(ev, handle, false, 1); /* the game waits on it; vi clears it */
        O2N_INFO("nn::vi::GetDisplayVsyncEvent: the display's vsync event");
    } else {
        O2N_ERR("nn::vi::GetDisplayVsyncEvent: no vsync event from vi (0x%x)", rc);
    }
    return rc;
}

static void hk_vi_close_display(void *display) {
    FIRST_CALL(H_VI_CLOSE_DISPLAY);
    if (display != &g_display || !__atomic_load_n(&g_display_opens, __ATOMIC_RELAXED)) {
        O2N_ERR("nn::vi::CloseDisplay(0x%lx): not an open display",
                (unsigned long)(uintptr_t)display);
        return;
    }
    __atomic_fetch_sub(&g_display_opens, 1u, __ATOMIC_RELAXED);
    O2N_INFO("nn::vi::CloseDisplay");
}

static uint32_t hk_vi_create_layer(void **out, void *display) {
    FIRST_CALL(H_VI_CREATE_LAYER);
    if (!out || display != &g_display)
        return RC_BAD_INPUT;
    if (!g_o2n_gfx.ready)
        return RC_NOT_INITIALIZED;
    if (__atomic_exchange_n(&g_layer_taken, true, __ATOMIC_ACQ_REL)) {
        O2N_ERR("nn::vi::CreateLayer: a second layer; the runtime has one (the application's)");
        return RC_ONE_LAYER;
    }
    static const char me[] = "nn::vi::CreateLayer";
    const uint32_t rc = open_layer(me);
    if (rc == 0u) {
        O2N_INFO("nn::vi::CreateLayer: the application's Switch 1 layer");
        show_hook_colour(me);
        *out = &g_layer;
    } else {
        __atomic_store_n(&g_layer_taken, false, __ATOMIC_RELEASE); /* it may try again */
    }
    return rc;
}

static void hk_vi_destroy_layer(void *layer) {
    FIRST_CALL(H_VI_DESTROY_LAYER);
    if (layer != &g_layer) {
        O2N_ERR("nn::vi::DestroyLayer(0x%lx): not a layer",
                (unsigned long)(uintptr_t)layer);
        return;
    }
    __atomic_store_n(&g_layer_taken, false, __ATOMIC_RELEASE);
    O2N_INFO("nn::vi::DestroyLayer");
}

static uint32_t hk_vi_get_native_window(void **out, void *layer) {
    FIRST_CALL(H_VI_GET_NATIVE_WINDOW);
    if (!out || layer != &g_layer || !__atomic_load_n(&g_layer_taken, __ATOMIC_ACQUIRE))
        return RC_BAD_INPUT;
    *out = g_o2n_gfx.window;
    O2N_INFO("nn::vi::GetNativeWindow: 0x%lx", (unsigned long)(uintptr_t)*out);
    return 0u;
}

static void hk_vi_set_vrr(void *display, bool enable) {
    (void)display;
    if (first_call(H_VI_SET_VRR)) {
        O2N_INFO("nn::vi::SetDisplayVrrCapability(%d): no Switch 1 counterpart (no VRR); ignored",
                 enable ? 1 : 0);
    }
}

static uint32_t hk_vi_swap_ext(void *layer, int32_t a, int32_t b) {
    static uint32_t told = 0;
    if (__atomic_fetch_add(&told, 1u, __ATOMIC_RELAXED) < 8u) {
        O2N_INFO("nn::vi::SetLayerExtendedSwapInterval(%s, %d, %d): "
                 "the runtime paces presents (fps_limit); logged only",
                 layer == &g_layer ? "the game's layer" : "another layer", a, b);
    }
    return 0u;
}

static void hk_vi_swap_ext_clear(void *layer) {
    if (first_call(H_VI_SWAP_EXT_CLEAR)) {
        O2N_INFO("nn::vi::ClearLayerExtendedSwapInterval(%s): "
                 "the runtime paces presents (fps_limit); logged only",
                 layer == &g_layer ? "the game's layer" : "another layer");
    }
}

static uint32_t hk_vi_hdr_status(bool *on, void *format, uint16_t *value, const void *display) {
    (void)display, (void)value, (void)format; /* read by nobody while HDR is off */
    if (!on)
        return RC_BAD_INPUT;
    if (first_call(H_VI_HDR_STATUS))
        O2N_INFO("nn::vi::QueryDisplayHdrStatus: no HDR output on the Switch 1");
    *on = false;
    return 0u;
}

static uint32_t hk_vi_vrr_supported(bool *out, const void *display) {
    (void)display;
    if (!out)
        return RC_BAD_INPUT;
    *out = false;
    if (first_call(H_VI_VRR_SUPPORTED))
        O2N_INFO("nn::vi::QueryDisplayVrrSupported: no VRR on the Switch 1");
    return 0u;
}

static void hk_vi_hdr_extended(void *layer, uint16_t a, uint16_t b) {
    (void)layer;
    if (first_call(H_VI_HDR_EXTENDED)) {
        O2N_INFO("nn::vi::SetLayerNextHdrExtendedContentLuminanceRangeMetadata(%u, %u): "
                 "no Switch 1 counterpart (no HDR); ignored", a, b);
    }
}

static void hk_vi_hdr_standard(void *layer, uint16_t a, uint16_t b) {
    (void)layer;
    if (first_call(H_VI_HDR_STANDARD)) {
        O2N_INFO("nn::vi::SetLayerNextHdrStandardContentLuminanceRangeMetadata(%u, %u): "
                 "no Switch 1 counterpart (no HDR); ignored", a, b);
    }
}

static void hk_vi_hdr_gamut(void *layer, int gamut) {
    (void)layer;
    if (first_call(H_VI_HDR_GAMUT)) {
        O2N_INFO("nn::vi::SetLayerNextHdrContentGamutMetadata(%d): "
                 "no Switch 1 counterpart (no HDR); ignored", gamut);
    }
}

static void hk_vi_hdr_gamut_clear(void *layer) {
    (void)layer;
    if (first_call(H_VI_HDR_GAMUT_CLEAR)) {
        O2N_INFO("nn::vi::ClearLayerNextHdrContentGamutMetadata: "
                 "no Switch 1 counterpart (no HDR); ignored");
    }
}

static void hk_vi_hdr_tone(void *layer, int mapping) {
    (void)layer;
    if (first_call(H_VI_HDR_TONE)) {
        O2N_INFO("nn::vi::SetLayerNextHdrToSdrToneMappingMetadata(%d): "
                 "no Switch 1 counterpart (no HDR); ignored", mapping);
    }
}

static void hk_vi_hdr_tone_clear(void *layer) {
    (void)layer;
    if (first_call(H_VI_HDR_TONE_CLEAR)) {
        O2N_INFO("nn::vi::ClearLayerNextHdrToSdrToneMappingMetadata: "
                 "no Switch 1 counterpart (no HDR); ignored");
    }
}

_Noreturn void o2n_hook_missing(uint32_t idx, uint64_t lr, uint64_t fp) {
    char caller[48];
    o2n_gate_describe(lr, caller, sizeof(caller));
    const char *what = "?";
    if (idx < g_o2n_gfx_hook_count)
        what = g_o2n_gfx_hooks[idx].name;
    O2N_ERR("%s is not implemented (the SDK's version needs the Switch 2 graphics supervisor); called from %s",
            what, caller);
    o2n_gate_log_backtrace(O2N_LOG_ERROR, fp);
    o2n_gate_stop_what(O2N_STOP_UNIMPLEMENTED, 1u, idx, lr, what);
    o2n_gate_park();
}

/* Rows of the table by namespace: the rest of the mangled name, our function. */
#define VI(n, f) {"_ZN2nn2vi" n, FN(hk_vi_##f)}
#define STPL(n, f) {"_ZN2nn10streamplay" n, FN(o2n_s2_stpl_##f)}
#define HID(n, f) {"_ZN2nn3hid" n, FN(o2n_s2_##f)}
/* One the game never calls as far as is known: it stops with its name. */
#define NONE(n) {n, MISSING}

const O2nHookDef g_o2n_gfx_hooks[] = {
    [H_INIT_GRAPHICS] = {"_ZN2nv18InitializeGraphicsEPvm", FN(hk_initialize_graphics)},
    [H_SET_ALLOCATOR] = {"_ZN2nv20SetGraphicsAllocatorEPFPvmmS0_EPFvS0_S0_EPFS0_S0_mS0_ES0_", FN(hk_set_graphics_allocator)},
    [H_NVN_BOOTSTRAP] = {"nvnBootstrapLoader", FN(hk_nvn_bootstrap_loader)},
    [H_VI_INITIALIZE] = VI("10InitializeEv", initialize),
    [H_VI_FINALIZE] = VI("8FinalizeEv", finalize),
    [H_VI_OPEN_DEFAULT_DISPLAY] = {"_ZN2nn2vi18OpenDefaultDisplayEPPNS0_7DisplayE", FN(hk_vi_open_default_display)},
    [H_VI_CLOSE_DISPLAY] = {"_ZN2nn2vi12CloseDisplayEPNS0_7DisplayE", FN(hk_vi_close_display)},
    [H_VI_CREATE_LAYER] = {"_ZN2nn2vi11CreateLayerEPPNS0_5LayerEPNS0_7DisplayE", FN(hk_vi_create_layer)},
    [H_VI_DESTROY_LAYER] = {"_ZN2nn2vi12DestroyLayerEPNS0_5LayerE", FN(hk_vi_destroy_layer)},
    [H_VI_GET_NATIVE_WINDOW] = {"_ZN2nn2vi15GetNativeWindowEPPvPNS0_5LayerE", FN(hk_vi_get_native_window)},
    [H_VI_SET_VRR] = {"_ZN2nn2vi23SetDisplayVrrCapabilityEPNS0_7DisplayEb", FN(hk_vi_set_vrr)},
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
    {"_ZN2nn10streamplay19GetGuestPadStyleSetERKNS0_10GuestPadIdE", FN(o2n_s2_stpl_pad_styles)},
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
    {"_ZN2nn3hid21GetMergedNmouseHandleEPNS0_12NmouseHandleE", FN(o2n_s2_nmouse_merged)},
    {"_ZN2nn3hid16GetNmouseHandlesEPNS0_12NmouseHandleEij", FN(o2n_s2_nmouse_handles)},
    {"_ZN2nn3hid16GetNmouseTypeSetEPNS_4util10BitFlagSetILi32ENS0_10NmouseTypeEEENS0_12NmouseHandleE", FN(o2n_s2_nmouse_types)},
    {"_ZN2nn3hid15GetNmouseStatesEPiPNS0_11NmouseStateEiNS0_12NmouseHandleE", FN(o2n_s2_nmouse_states)},
    {"_ZN2nn3hid32SetNmouseButtonConfigJoyLeftJcmsERKNS0_29NmouseButtonConfigJoyLeftJcmsE", FN(o2n_s2_nmouse_config)},
    {"_ZN2nn3hid33SetNmouseButtonConfigJoyRightJcmsERKNS0_30NmouseButtonConfigJoyRightJcmsE", FN(o2n_s2_nmouse_config)},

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

    {"_ZN2nn5codec5video10InitializeEv", MISSING},
    {"_ZN2nn5codec5video8FinalizeEv", MISSING},
    {"_ZN2nn5codec31CalculateDecoderImagePoolBufferEPmS1_RKNS0_27VideoDecoderImagePreferenceEj", MISSING},
    {"_ZN2nn5codec31CalculateEncoderImagePoolBufferEPmS1_RKNS0_27VideoEncoderImagePreferenceEj", MISSING},
    {"_ZN2nn5codec24FinalizeDecoderImagePoolEPNS0_25VideoDecoderImagePoolTypeE", MISSING},
    {"_ZN2nn5codec24FinalizeEncoderImagePoolEPNS0_25VideoEncoderImagePoolTypeE", MISSING},
    {"_ZN2nn5codec26InitializeDecoderImagePoolEPNS0_25VideoDecoderImagePoolTypeEPvmRKNS0_27VideoDecoderImagePreferenceEjNS0_9CodecModeE", MISSING},
    {"_ZN2nn5codec26InitializeEncoderImagePoolEPNS0_25VideoEncoderImagePoolTypeEPvmRKNS0_27VideoEncoderImagePreferenceEj", MISSING},
    {"_ZN2nn5codec26ReadDecoderOutputImageNv12EPKNS0_25VideoDecoderImagePoolTypeEjttttPvmmS4_mm", MISSING},
    {"_ZN2nn5codec26ReadDecoderOutputImageRgbaEPKNS0_25VideoDecoderImagePoolTypeEjttttPvmm", MISSING},
    {"_ZN2nn5codec26WriteEncoderInputImageNv12EPKNS0_25VideoEncoderImagePoolTypeEjPKvmmS5_mmtttt", MISSING},
    NONE("_Z24nvnNativeImageInitializeP14NVNnativeImagePK21NVNnativeImageBuilder"),
    NONE("_Z22nvnNativeImageFinalizeP14NVNnativeImage"),
    NONE("_Z35nvnTextureInitializeFromNativeImageP10NVNtextureP14NVNnativeImage"),
};

const uint32_t g_o2n_gfx_hook_count = O2N_ARRAY_SIZE(g_o2n_gfx_hooks);

_Static_assert(O2N_ARRAY_SIZE(g_o2n_gfx_hooks) <= O2N_HOOK_TABLE_MAX, "hook table");
