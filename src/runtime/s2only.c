/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "o2n/gift.h"
#include "o2n/iface.h"
#include "o2n/log.h"
#include "o2n/s2clock.h"
#include "o2n/s2only.h"
#include "o2n/util.h"

#define S2_ONCE(msg)                                                        \
    do {                                                                    \
        static bool s_logged;                                               \
        if (!__atomic_exchange_n(&s_logged, true, __ATOMIC_RELAXED))        \
            O2N_INFO("s2only: " msg);                                       \
    } while (0)

#define STPL_RC_NO_GUEST   0x3D1Fu
#define NIFM_V1_SIZE       0x17Cu
#define NIFM_SLOT_RELEASE  1u
#define NIFM_SLOT_CMD5     7u
#define S2_TIME_FAIL       (116u | (1u << 9))
#define TICK_HZ            19200000u

static O2nS2Nifm g_nifm;
static O2nS2Events g_ev;
static bool g_online;
static uint32_t g_clock_date;
static int64_t g_clock_target;
static uint64_t g_clock_tick0;
static uint64_t g_clock_slot;
static O2nS2ClockFn g_clock_internal;
static bool g_clock_ok;
static O2nS2Clock g_clock;
static bool g_clock_pending;
static uint32_t g_nifm_ip;

static int64_t days_from_civil(int64_t y, int m, int d) {
    y -= (m <= 2);
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    int64_t yoe = y - era * 400;
    int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

static uint64_t system_tick(void) {
    uint64_t t;
    __asm__ volatile("mrs %0, cntpct_el0" : "=r"(t));
    return t;
}

static int64_t game_clock(void) {
    return g_clock_target + (int64_t)((system_tick() - g_clock_tick0) / TICK_HZ);
}

static uint32_t console_time(int64_t *out) {
    uint64_t g = g_clock_slot ? *(const volatile uint64_t *)(uintptr_t)g_clock_slot : 0ull;
    return o2n_s2_clock_base(g, g_clock_internal, out);
}

static uint32_t shifted_time(int64_t *out) {
    uint32_t rc = console_time(out);
    if (rc) return rc;
    if (__atomic_exchange_n(&g_clock_pending, false, __ATOMIC_RELAXED))
        o2n_s2_set_clock_offset(g_clock_target - *out);
    *out = o2n_s2_rate_read(&g_clock, *out, true);
    return 0u;
}

/* nn::streamplay */
uint64_t o2n_s2_stpl_memory_size(int type, int mode, int n) {
    (void)type; (void)mode; (void)n;
    S2_ONCE("nn::streamplay::GetRequiredMemorySize: one page (no Switch 1 service keeps state)");
    return 0x1000ull;
}

uint32_t o2n_s2_stpl_initialize(int type, int mode, void *work, size_t size) {
    (void)type; (void)mode; (void)work; (void)size;
    S2_ONCE("nn::streamplay::Initialize: no GameShare on a Switch 1; ready, no session, no guest");
    return 0u;
}

void o2n_s2_stpl_finalize(void) {
    S2_ONCE("nn::streamplay::Finalize: nothing to release");
}

void o2n_s2_stpl_create_displays(int n) {
    (void)n;
    S2_ONCE("nn::streamplay::CreateIndividualDisplays: no guest, no guest display");
}

void *o2n_s2_stpl_native_window(int guest) {
    (void)guest;
    S2_ONCE("nn::streamplay::GetNativeWindowHandle: no guest window (NULL)");
    return NULL;
}

void o2n_s2_stpl_connection_state(uint32_t *state) {
    S2_ONCE("nn::streamplay::GetConnectionState: not connected (0)");
    if (state) *state = 0u;
}

void o2n_s2_stpl_set_styles(uint32_t styles) {
    (void)styles;
    S2_ONCE("nn::streamplay::SetSupportedGuestNpadStyleSet: no guest to apply it to");
}

void o2n_s2_stpl_set_hold(uint32_t hold) {
    (void)hold;
    S2_ONCE("nn::streamplay::SetGuestNpadJoyHoldType: no guest to apply it to");
}

void o2n_s2_stpl_set_features(uint32_t features) {
    (void)features;
    S2_ONCE("nn::streamplay::SetSupportedHidFeatureSet: no guest to apply it to");
}

uint32_t o2n_s2_stpl_open_matchmake(void *session, const void *config) {
    (void)session; (void)config;
    S2_ONCE("nn::streamplay::OpenSessionWithMatchmakeSupport: no guest can join on a Switch 1; answered as the matchmaking ending with no guest (0x3d1f)");
    return STPL_RC_NO_GUEST;
}

void o2n_s2_stpl_close_session(void) {
    S2_ONCE("nn::streamplay::CloseSession: no session was opened (no guest can join on a Switch 1); nothing to close");
}

uint32_t o2n_s2_stpl_pad_styles(const void *id) {
    (void)id;
    S2_ONCE("nn::streamplay::GetGuestPadStyleSet: no guest pad (0)");
    return 0u;
}

int o2n_s2_stpl_pad_states(void *out, int n, const void *id) {
    (void)out; (void)n; (void)id;
    S2_ONCE("nn::streamplay::GetGuestPadStates: no guest pad (0 states)");
    return 0;
}

uint32_t o2n_s2_stpl_guest_hold(void) {
    S2_ONCE("nn::streamplay::GetGuestNpadJoyHoldType: no guest (vertical, 0)");
    return 0u;
}

/* nn::hid Jcms / Nmouse */
void o2n_s2_jcms_initialize(void *work, size_t size) {
    (void)work; (void)size;
    S2_ONCE("nn::hid::InitializeJcms: no Joy-Con 2 mouse sensor on a Switch 1");
}

void o2n_s2_jcms_finalize(void) {
    S2_ONCE("nn::hid::FinalizeJcms: nothing to release");
}

uint32_t o2n_s2_jcms_handle(const uint32_t *id, const uint32_t *type) {
    S2_ONCE("nn::hid::GetJcmsHandle: npad id | type << 8");
    uint32_t a = id ? (*id & 0xFFu) : 0u;
    uint32_t b = type ? ((*type & 0xFFu) << 8) : 0u;
    return a | b;
}

void o2n_s2_jcms_start(const uint32_t *handle) {
    (void)handle;
    S2_ONCE("nn::hid::StartJcms: no sensor to start");
}

void o2n_s2_jcms_state(void *out, const uint32_t *handle) {
    (void)handle;
    S2_ONCE("nn::hid::GetJcmsState: cleared (no sensor connected)");
    if (out) o2n_memset(out, 0, 32u);
}

int o2n_s2_jcms_states(void *out, int n, const uint32_t *handle) {
    (void)handle;
    S2_ONCE("nn::hid::GetJcmsStates: one cleared state (no sensor connected)");
    if (!out || n < 1) return 0;
    o2n_memset(out, 0, 32u);
    return 1;
}

void o2n_s2_jcms_stop(const uint32_t *handle) {
    (void)handle;
    S2_ONCE("nn::hid::StopJcms: no sensor to stop");
}

void o2n_s2_nmouse_initialize(void *work, size_t size, int w, int h) {
    (void)work; (void)size; (void)w; (void)h;
    S2_ONCE("nn::hid::InitializeNmouse: no Joy-Con 2 mouse pointer on a Switch 1");
}

void o2n_s2_nmouse_finalize(void) {
    S2_ONCE("nn::hid::FinalizeNmouse: nothing to release");
}

void o2n_s2_nmouse_sources(uint32_t types) {
    (void)types;
    S2_ONCE("nn::hid::SetMergedNmouseSourceTypes: no device");
}

bool o2n_s2_nmouse_merged(uint64_t *out) {
    S2_ONCE("nn::hid::GetMergedNmouseHandle: handle 0, with no states");
    if (out) *out = 0ull;
    return true;
}

int o2n_s2_nmouse_handles(void *out, int n, uint32_t id) {
    (void)out; (void)n; (void)id;
    S2_ONCE("nn::hid::GetNmouseHandles: none");
    return 0;
}

bool o2n_s2_nmouse_types(uint32_t *out, uint64_t handle) {
    (void)handle;
    S2_ONCE("nn::hid::GetNmouseTypeSet: none");
    if (out) *out = 0u;
    return true;
}

bool o2n_s2_nmouse_states(int *count, void *out, int n, uint64_t handle) {
    (void)out; (void)n; (void)handle;
    S2_ONCE("nn::hid::GetNmouseStates: none");
    if (count) *count = 0;
    return true;
}

void o2n_s2_nmouse_config(const void *config) {
    (void)config;
    S2_ONCE("nn::hid::SetNmouseButtonConfigJoy*Jcms: no sensor to configure");
}

/* nn::nifm */
void o2n_s2_nifm_set_sdk(const O2nS2Nifm *sdk) {
    g_nifm = *sdk;
}

bool o2n_s2_nifm_is_cmd5(const uint32_t *thunk) {
    bool has_sz = false, has_cmd = false;
    for (int i = 0; i < 4; i++) {
        if (thunk[i] == 0x52802F82u) has_sz = true;
        if (thunk[i] == 0x528000A3u) has_cmd = true;
    }
    return has_sz && has_cmd;
}

uint32_t o2n_s2_nifm_current_profile(void *out) {
    if (!g_nifm.general_service || !g_nifm.convert_v1) {
        S2_ONCE("nn::nifm::GetCurrentNetworkProfile: the SDK's general service or profile converter was not found; answered with an error (Switch 1 nifm has no command 101)");
        return O2N_IPC_RC_UNKNOWN_COMMAND;
    }
    void *gs = NULL;
    uint32_t (*get_gs)(void **) = (uint32_t (*)(void **))(uintptr_t)g_nifm.general_service;
    uint32_t rc = get_gs(&gs);
    if (rc == 0u && gs) {
        void *const *vt = *(void *const *const *)gs;
        if (!o2n_s2_nifm_is_cmd5((const uint32_t *)vt[NIFM_SLOT_CMD5])) {
            S2_ONCE("nn::nifm::GetCurrentNetworkProfile: the proxy's slot 7 is not command 5; answered with an error (Switch 1 nifm has no command 101)");
            rc = O2N_IPC_RC_UNKNOWN_COMMAND;
        } else {
            S2_ONCE("nn::nifm::GetCurrentNetworkProfile: sent as Switch 1 IGeneralService command 5 (0x17c-byte profile) and converted by the SDK");
            uint64_t buf[(NIFM_V1_SIZE + 7u) / 8u];
            o2n_memset(buf, 0, sizeof(buf));
            uint32_t (*cmd5)(void *, void *) = (uint32_t (*)(void *, void *))vt[NIFM_SLOT_CMD5];
            rc = cmd5(gs, buf);
            if (rc == 0u) {
                void (*conv)(void *, const void *) = (void (*)(void *, const void *))(uintptr_t)g_nifm.convert_v1;
                conv(out, buf);
            }
        }
        void (*rel)(void *) = (void (*)(void *))vt[NIFM_SLOT_RELEASE];
        rel(gs);
    }
    return rc;
}

/* Online events & game clock */
void o2n_s2_events_set(const O2nS2Events *sdk, bool online, uint32_t clock_date) {
    g_ev = *sdk;
    g_online = online;
    g_clock_date = clock_date;
    uint64_t internal_addr = 0;
    if (sdk->user_time && sdk->user_time_code &&
        o2n_s2_clock_decode(sdk->user_time_code, sdk->user_time, &g_clock_slot, &internal_addr)) {
        g_clock_internal = (O2nS2ClockFn)(uintptr_t)internal_addr;
        g_clock_ok = true;
        g_clock_pending = (clock_date != 0u);
    } else {
        O2N_INFO("s2only: user clock function not recognised, live time travel off");
    }
    if (clock_date != 0u) {
        g_clock_target = days_from_civil(clock_date / 10000u,
                                         (int)((clock_date / 100u) % 100u),
                                         (int)(clock_date % 100u)) * 86400 + 12 * 3600;
        g_clock_tick0 = system_tick();
    }
    O2N_INFO("s2only: online events %s; game clock %s%04u-%02u-%02u%s; the console's user clock function %s",
             online ? "on" : "off",
             clock_date ? "from noon UTC of " : "the console's",
             clock_date / 10000u, (clock_date / 100u) % 100u, clock_date % 100u,
             clock_date ? "" : " (no shift)",
             sdk->user_time ? "found" : "missing");
}

void o2n_s2_nifm_set_ip(uint32_t ip) {
    __atomic_store_n(&g_nifm_ip, ip, __ATOMIC_RELAXED);
}

bool o2n_s2_nifm_available(void) {
    S2_ONCE("nn::nifm::IsNetworkAvailable: yes (online events)");
    return true;
}

uint32_t o2n_s2_nifm_address(uint32_t *out) {
    uint32_t ip = __atomic_load_n(&g_nifm_ip, __ATOMIC_RELAXED);
    if (ip) {
        S2_ONCE("nn::nifm::GetCurrentPrimaryIpAddress: console IP (LAN / online)");
        *out = ip;
    } else {
        S2_ONCE("nn::nifm::GetCurrentPrimaryIpAddress: 192.0.2.2 (offline placeholder)");
        *out = 0x020000C0u;
    }
    return 0u;
}

uint32_t o2n_s2_ntc_result(void *task) {
    (void)task;
    S2_ONCE("nn::time network clock check: succeeded (online events)");
    return 0u;
}

uint32_t o2n_s2_bcat_result(const void *progress) {
    (void)progress;
    S2_ONCE("nn::bcat delivery cache sync: synced, the cache stays empty (online events)");
    return 0u;
}

/* --- Mystery Gift from the user's own gift files (o2n/gift.h) ------------------------------
   The game's DeliveryCacheDirectory and DeliveryCacheFile objects are the
   SDK's, at least 8 bytes (they hold a service session); while these hooks
   are installed the constructor, every call and the destructor are ours, and
   the first 8 bytes hold the store's directory or file (0: none open). The
   files were read at boot; nothing here touches the SD card. A name that
   fails the delivery cache's rule, or names nothing, answers fs PathNotFound
   (2002), as PK-Recomp's reviewed delivery cache reader does. */

#define GIFT_NOT_FOUND (2u | (1002u << 9))
#define GIFT_LOGS 32

static void gift_log(const char *what, const char *dir, const char *file, bool found)
{
    static uint32_t n;
    if (__atomic_fetch_add(&n, 1, __ATOMIC_RELAXED) < GIFT_LOGS) {
        O2N_INFO("s2only: gifts: %s %s%s%s: %s", what, dir, file ? "/" : "", file ? file : "",
                 found ? "served" : "not found");
    }
}

uint32_t o2n_s2_gift_mount(void)
{
    S2_ONCE("nn::bcat::MountDeliveryCacheStorage: the gift folder read at boot");
    return 0;
}

void o2n_s2_gift_unmount(void)
{
}

void o2n_s2_gift_dir_new(void *self)
{
    o2n_wr64(self, 0);
}

void o2n_s2_gift_dir_end(void *self)
{
    o2n_wr64(self, 0);
}

uint32_t o2n_s2_gift_dir_open(void *self, const char *name)
{
    const O2nGiftDir *d = o2n_gift_field_ok(name) ? o2n_gift_dir(o2n_gift_cache(), name) : NULL;
    gift_log("directory", o2n_gift_field_ok(name) ? name : "(bad name)", NULL, d != NULL);
    o2n_wr64(self, (uint64_t)(uintptr_t)d);
    return d ? 0 : GIFT_NOT_FOUND;
}

uint32_t o2n_s2_gift_dir_read(void *self, int32_t *out, void *entries, int32_t max)
{
    const O2nGiftDir *d = (const O2nGiftDir *)(uintptr_t)o2n_rd64(self);
    if (!d || !out) {
        return GIFT_NOT_FOUND;
    }
    *out = o2n_gift_list(d, (O2nGiftEntry *)entries, max);
    return 0;
}

void o2n_s2_gift_file_new(void *self)
{
    o2n_wr64(self, 0);
}

void o2n_s2_gift_file_end(void *self)
{
    o2n_wr64(self, 0);
}

static uint32_t gift_open(void *self, const char *dir, const char *file)
{
    const O2nGiftFile *f = o2n_gift_file(o2n_gift_cache(), dir, file);
    gift_log("file", dir, file, f != NULL);
    o2n_wr64(self, (uint64_t)(uintptr_t)f);
    return f ? 0 : GIFT_NOT_FOUND;
}

uint32_t o2n_s2_gift_file_open(void *self, const char *dir, const char *file)
{
    if (!o2n_gift_field_ok(dir) || !o2n_gift_field_ok(file)) {
        gift_log("file", "(bad name)", NULL, false);
        o2n_wr64(self, 0);
        return GIFT_NOT_FOUND;
    }
    return gift_open(self, dir, file);
}

uint32_t o2n_s2_gift_file_open_path(void *self, const char *path)
{
    char dir[O2N_GIFT_NAME], file[O2N_GIFT_NAME];
    if (!o2n_gift_split(path, dir, file)) {
        gift_log("file", "(bad path)", NULL, false);
        o2n_wr64(self, 0);
        return GIFT_NOT_FOUND;
    }
    return gift_open(self, dir, file);
}

uint32_t o2n_s2_gift_file_read(void *self, uint64_t *out, int64_t offset, void *buf, uint64_t size)
{
    const O2nGiftFile *f = (const O2nGiftFile *)(uintptr_t)o2n_rd64(self);
    if (!f || !out) {
        return GIFT_NOT_FOUND;
    }
    *out = o2n_gift_read(f, offset, buf, size);
    return 0;
}

int64_t o2n_s2_gift_file_size(void *self)
{
    const O2nGiftFile *f = (const O2nGiftFile *)(uintptr_t)o2n_rd64(self);
    return f ? f->entry.size : 0;
}

bool o2n_s2_clock_live(void) {
    return g_clock_ok;
}

int64_t o2n_s2_clock_offset(void) {
    int64_t t = 0;
    bool have = g_clock_internal && (console_time(&t) == 0u);
    return o2n_s2_rate_offset_now(&g_clock, have, t);
}

void o2n_s2_set_clock_offset(int64_t seconds) {
    __atomic_store_n(&g_clock_pending, false, __ATOMIC_RELAXED);
    int64_t t = 0;
    bool have = g_clock_internal && (console_time(&t) == 0u);
    o2n_s2_rate_offset(&g_clock, seconds, have, t);
    O2N_INFO("s2only: game clock offset now %lld s", (long long)seconds);
}

bool o2n_s2_set_clock_rate(uint32_t percent) {
    int64_t t = 0;
    if (!g_clock_ok || !g_clock_internal || console_time(&t) != 0u) return false;
    int64_t v = o2n_s2_rate_set(&g_clock, t, percent);
    O2N_INFO("s2only: game clock speed now 100/%u (game time %lld, offset %lld s)",
             percent <= 100u ? 100u : percent, (long long)v, (long long)(v - t));
    return true;
}

uint32_t o2n_s2_clock_rate(void) {
    return o2n_s2_rate_percent(&g_clock);
}

int64_t o2n_s2_console_now(void) {
    int64_t t = 0;
    return (g_clock_internal && console_time(&t) == 0u) ? t : 0;
}

uint32_t o2n_s2_user_time(int64_t *out) {
    if (g_clock_ok) {
        S2_ONCE("nn::time user clock: the console's time plus the game clock offset");
        return shifted_time(out);
    }
    S2_ONCE("nn::time user clock: the game's clock (clock_date)");
    *out = game_clock();
    return 0u;
}

uint32_t o2n_s2_net_time(int64_t *out) {
    if (g_clock_ok) {
        S2_ONCE("nn::time network clock: the user clock plus the game clock offset");
        return shifted_time(out);
    }
    if (g_clock_date != 0u) {
        *out = game_clock();
        return 0u;
    }
    S2_ONCE("nn::time network clock: the user clock (online events)");
    if (g_ev.user_time)
        return ((uint32_t (*)(int64_t *))(uintptr_t)g_ev.user_time)(out);
    return S2_TIME_FAIL;
}

int64_t o2n_s2_net_now(void) {
    int64_t t = 0;
    return o2n_s2_net_time(&t) == 0u ? t : 0;
}
