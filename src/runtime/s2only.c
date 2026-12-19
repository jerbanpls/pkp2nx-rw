/*
 * Switch 2 SDK features that have no Switch 1 service, and one SDK call that
 * needs an older Switch 1 command (nn::nifm, at the end). GameShare guests
 * (nn::streamplay, service stpl:u) and the Joy-Con 2 mouse sensor and pointer
 * (nn::hid Jcms and Nmouse). Unhooked, their SDK code asks sm for a service
 * that is never registered (sm defers such a request: the game would wait
 * forever without a word) or sends hid commands the Switch 1's hid does not
 * have. A Switch 1 has no GameShare guest and no mouse sensor, and these
 * answer exactly that: no guest, no display, not connected, no sensor, no
 * pointer state. Calls that open a session (a player action) are not here:
 * the hook table sends them to the missing-function stop, which names them.
 *
 * Semantics (return values, handle encoding, state sizes) are the facts the
 * reference HLE documents for these calls; signatures follow the mangled
 * names: references are pointers, enums and BitFlagSet<32> are 32-bit
 * values, handles are passed by value.
 *
 * Game threads: general registers only, no newlib (app/Makefile).
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "o2n/gift.h"
#include "o2n/iface.h"
#include "o2n/log.h"
#include "o2n/s2only.h"
#include "o2n/s2clock.h"
#include "o2n/util.h"

#define FIRST(what)                                                                                \
    do {                                                                                           \
        static bool once_;                                                                         \
        if (!__atomic_exchange_n(&once_, true, __ATOMIC_RELAXED)) {                                \
            O2N_INFO("s2only: " what);                                                             \
        }                                                                                          \
    } while (0)

/* --- nn::streamplay (GameShare) ------------------------------------------------ */

uint64_t o2n_s2_stpl_memory_size(int type, int mode, int n)
{
    (void)type;
    (void)mode;
    (void)n;
    FIRST("nn::streamplay::GetRequiredMemorySize: one page (no Switch 1 service keeps state)");
    return 0x1000;
}

uint32_t o2n_s2_stpl_initialize(int type, int mode, void *work, size_t size)
{
    (void)type;
    (void)mode;
    (void)work;
    (void)size;
    FIRST("nn::streamplay::Initialize: no GameShare on a Switch 1; ready, no session, no guest");
    return 0;
}

void o2n_s2_stpl_finalize(void)
{
    FIRST("nn::streamplay::Finalize: nothing to release");
}

void o2n_s2_stpl_create_displays(int n)
{
    FIRST("nn::streamplay::CreateIndividualDisplays: no guest, no guest display");
    (void)n;
}

void *o2n_s2_stpl_native_window(int guest)
{
    (void)guest;
    FIRST("nn::streamplay::GetNativeWindowHandle: no guest window (NULL)");
    return NULL;
}

void o2n_s2_stpl_connection_state(uint32_t *state)
{
    FIRST("nn::streamplay::GetConnectionState: not connected (0)");
    if (state) {
        *state = 0;
    }
}

void o2n_s2_stpl_set_styles(uint32_t styles)
{
    (void)styles;
    FIRST("nn::streamplay::SetSupportedGuestNpadStyleSet: no guest to apply it to");
}

void o2n_s2_stpl_set_hold(uint32_t hold)
{
    (void)hold;
    FIRST("nn::streamplay::SetGuestNpadJoyHoldType: no guest to apply it to");
}

/* The SDK's own aborts unless its GameShare library was initialized, which
   the Initialize above leaves alone. A game can set the features right after
   Initialize, before it opens a session. */
void o2n_s2_stpl_set_features(uint32_t features)
{
    (void)features;
    FIRST("nn::streamplay::SetSupportedHidFeatureSet: no guest to apply it to");
}

/* The SDK shows its matchmaking applet (0x01000024, which a Switch 1 does
   not have) and answers 0x3d1f when it ends with no guest, leaving the
   session info alone. On a Switch 1 no guest can join, so that is the
   answer. A game then takes the GameShare start as ended without showing an
   error, and finalizes. */
#define STPL_RC_NO_GUEST 0x3d1fu

uint32_t o2n_s2_stpl_open_matchmake(void *session, const void *config)
{
    (void)session;
    (void)config;
    FIRST("nn::streamplay::OpenSessionWithMatchmakeSupport: no guest can join on a Switch 1; "
          "answered as the matchmaking ending with no guest (0x3d1f)");
    return STPL_RC_NO_GUEST;
}

/* No session is ever opened here (above), so there is none to close. A
   game's GameShare streaming step can queue CloseSession when it is asked to
   quit, which can happen before its no-guest finalize has ended the step. */
void o2n_s2_stpl_close_session(void)
{
    FIRST("nn::streamplay::CloseSession: no session was opened (no guest can join on a "
          "Switch 1); nothing to close");
}

uint32_t o2n_s2_stpl_pad_styles(const void *id)
{
    (void)id;
    FIRST("nn::streamplay::GetGuestPadStyleSet: no guest pad (0)");
    return 0;
}

int o2n_s2_stpl_pad_states(void *out, int n, const void *id)
{
    (void)out;
    (void)n;
    (void)id;
    FIRST("nn::streamplay::GetGuestPadStates: no guest pad (0 states)");
    return 0;
}

/* The SDK aborts unless its GameShare library was initialized, which the
   Initialize above leaves alone. The guest pad, six-axis, Jcms and
   vibration reads instead answer a disconnected guest from SDK code. There
   is never a guest; 0 is the vertical hold. */
uint32_t o2n_s2_stpl_guest_hold(void)
{
    FIRST("nn::streamplay::GetGuestNpadJoyHoldType: no guest (vertical, 0)");
    return 0;
}

/* --- nn::hid Joy-Con 2 mouse sensor (Jcms) and pointer (Nmouse) ---------------- */

void o2n_s2_jcms_initialize(void *work, size_t size)
{
    (void)work;
    (void)size;
    FIRST("nn::hid::InitializeJcms: no Joy-Con 2 mouse sensor on a Switch 1");
}

void o2n_s2_jcms_finalize(void)
{
    FIRST("nn::hid::FinalizeJcms: nothing to release");
}

/* The SDK's own encoding: npad id in the low byte, the Jcms type above it. */
uint32_t o2n_s2_jcms_handle(const uint32_t *id, const uint32_t *type)
{
    FIRST("nn::hid::GetJcmsHandle: npad id | type << 8");
    return (id ? *id & 0xFF : 0) | (type ? (*type & 0xFF) << 8 : 0);
}

void o2n_s2_jcms_start(const uint32_t *handle)
{
    (void)handle;
    FIRST("nn::hid::StartJcms: no sensor to start");
}

/* A JcmsState is 32 bytes; cleared means sampling number 0, no movement,
   attributes 0 (not connected). */
void o2n_s2_jcms_state(void *out, const uint32_t *handle)
{
    (void)handle;
    FIRST("nn::hid::GetJcmsState: cleared (no sensor connected)");
    if (out) {
        o2n_memset(out, 0, 32);
    }
}

/* As GetJcmsState: one cleared state, if there is room for one. */
int o2n_s2_jcms_states(void *out, int n, const uint32_t *handle)
{
    (void)handle;
    FIRST("nn::hid::GetJcmsStates: one cleared state (no sensor connected)");
    if (!out || n < 1) {
        return 0;
    }
    o2n_memset(out, 0, 32);
    return 1;
}

void o2n_s2_jcms_stop(const uint32_t *handle)
{
    (void)handle;
    FIRST("nn::hid::StopJcms: no sensor to stop");
}

void o2n_s2_nmouse_initialize(void *work, size_t size, int w, int h)
{
    (void)work;
    (void)size;
    (void)w;
    (void)h;
    FIRST("nn::hid::InitializeNmouse: no Joy-Con 2 mouse pointer on a Switch 1");
}

void o2n_s2_nmouse_finalize(void)
{
    FIRST("nn::hid::FinalizeNmouse: nothing to release");
}

void o2n_s2_nmouse_sources(uint32_t types)
{
    (void)types;
    FIRST("nn::hid::SetMergedNmouseSourceTypes: no device");
}

/* The merged pointer: handle 0, which has no states. These calls return the
   SDK's bool (success). */
bool o2n_s2_nmouse_merged(uint64_t *out)
{
    FIRST("nn::hid::GetMergedNmouseHandle: handle 0, with no states");
    if (out) {
        *out = 0;
    }
    return true;
}

int o2n_s2_nmouse_handles(void *out, int n, uint32_t id)
{
    (void)out;
    (void)n;
    (void)id;
    FIRST("nn::hid::GetNmouseHandles: none");
    return 0;
}

bool o2n_s2_nmouse_types(uint32_t *out, uint64_t handle)
{
    (void)handle;
    FIRST("nn::hid::GetNmouseTypeSet: none");
    if (out) {
        *out = 0;
    }
    return true;
}

bool o2n_s2_nmouse_states(int *count, void *out, int n, uint64_t handle)
{
    (void)out;
    (void)n;
    (void)handle;
    FIRST("nn::hid::GetNmouseStates: none");
    if (count) {
        *count = 0;
    }
    return true;
}

void o2n_s2_nmouse_config(const void *config)
{
    (void)config;
    FIRST("nn::hid::SetNmouseButtonConfigJoy*Jcms: no sensor to configure");
}

/* --- nn::nifm network profile ------------------------------------------------- */

/* The Switch 2 SDK's nn::nifm::GetCurrentNetworkProfile asks IGeneralService
   for command 101, a 0x1b4-byte profile (sf::NetworkProfileDataV2). A
   Switch 1's nifm does not have it: a recent Switch 1 SDK's proxy for that
   interface ends at command 57. A Switch 1 server answers a command it does
   not know with an error (fs) or closes the session (am). The SDK's
   GetCurrentProxySetting calls it. This does what the SDK function does,
   with Switch 1 command 5 in place of 101: GetCurrentNetworkProfile in the
   older 0x17c-byte layout (sf::NetworkProfileDataV1), which a Switch 1 SDK
   asks for and the Switch 2 SDK's proxy still has. The SDK's own converter
   turns that layout into its NetworkProfileDataV2. */
#define NIFM_V1_SIZE 0x17cu
#define NIFM_SLOT_RELEASE 1u
#define NIFM_SLOT_CMD5 7u /* proxy vtable offset 56 */

static O2nS2Nifm g_nifm;

void o2n_s2_nifm_set_sdk(const O2nS2Nifm *sdk)
{
    g_nifm = *sdk;
}

/* The proxy thunk for command 5 loads the profile size and the command ID
   (mov w2, #0x17c; mov w3, #5) before it branches to the request code. */
bool o2n_s2_nifm_is_cmd5(const uint32_t *thunk)
{
    bool size = false, cmd = false;
    for (unsigned i = 0; i < 4; i++) {
        size |= thunk[i] == 0x52802F82u;
        cmd |= thunk[i] == 0x528000A3u;
    }
    return size && cmd;
}

uint32_t o2n_s2_nifm_current_profile(void *out)
{
    typedef uint32_t (*GetFn)(void **);
    typedef uint32_t (*Cmd5Fn)(void *, void *);
    typedef void (*ReleaseFn)(void *);
    typedef void (*ConvertFn)(void *, const void *);
    if (!g_nifm.general_service || !g_nifm.convert_v1) {
        FIRST("nn::nifm::GetCurrentNetworkProfile: the SDK's general service or profile "
              "converter was not found; answered with an error (Switch 1 nifm has no command "
              "101)");
        return O2N_IPC_RC_UNKNOWN_COMMAND;
    }
    void *gs = NULL;
    uint32_t rc = ((GetFn)(uintptr_t)g_nifm.general_service)(&gs);
    if (rc == 0 && gs) {
        void *const *vt = *(void *const *const *)gs;
        if (!o2n_s2_nifm_is_cmd5((const uint32_t *)vt[NIFM_SLOT_CMD5])) {
            FIRST("nn::nifm::GetCurrentNetworkProfile: the proxy's slot 7 is not command 5; "
                  "answered with an error (Switch 1 nifm has no command 101)");
            rc = O2N_IPC_RC_UNKNOWN_COMMAND;
        } else {
            FIRST("nn::nifm::GetCurrentNetworkProfile: sent as Switch 1 IGeneralService "
                  "command 5 (0x17c-byte profile) and converted by the SDK");
            uint64_t buf[(NIFM_V1_SIZE + 7) / 8];
            o2n_memset(buf, 0, sizeof(buf));
            rc = ((Cmd5Fn)vt[NIFM_SLOT_CMD5])(gs, buf);
            if (rc == 0) {
                ((ConvertFn)(uintptr_t)g_nifm.convert_v1)(out, buf);
            }
        }
    }
    if (gs) {
        void *const *vt = *(void *const *const *)gs;
        ((ReleaseFn)vt[NIFM_SLOT_RELEASE])(gs);
    }
    return rc;
}

/* --- online events and the game's clock (o2n/s2only.h) ------------------------ */

/* The hooks of this section replace the SDK's functions: their first
   instruction becomes a branch here and the original never runs (hook.h).
   So none of them calls the function it replaces; they answer by
   themselves, and boot.c installs only the ones the settings need. */

/* A time failure (module 116, 1). */
#define S2_TIME_FAIL (116u | (1u << 9))
#define TICK_HZ 19200000u /* the system tick: the counter of every Switch */

static O2nS2Events g_ev;
static bool g_online;
static uint32_t g_clock_date;
static int64_t g_clock_target; /* the game's clock at its start: noon UTC of clock_date */
static uint64_t g_clock_tick0; /* the system tick then */
static uint64_t g_clock_slot; /* the SDK user clock's pointer slot (s2clock.h) */
static O2nS2ClockFn g_clock_internal;
static bool g_clock_ok; /* the user clock function was recognised */
static O2nS2Clock g_clock; /* the game clock offset and speed (s2clock.h; any thread) */
static bool g_clock_pending; /* clock_date: the offset is set at the first read */

/* Days from 1970-01-01 to the date (proleptic Gregorian). */
static int64_t days_from_civil(int64_t y, int m, int d)
{
    y -= m <= 2;
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    int64_t yoe = y - era * 400;
    int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

static uint64_t system_tick(void)
{
    uint64_t v;
    __asm__ volatile("mrs %0, cntpct_el0" : "=r"(v));
    return v;
}

void o2n_s2_events_set(const O2nS2Events *sdk, bool online, uint32_t clock_date)
{
    g_ev = *sdk;
    g_online = online;
    g_clock_date = clock_date;
    if (sdk->user_time && sdk->user_time_code &&
        o2n_s2_clock_decode(sdk->user_time_code, sdk->user_time, &g_clock_slot,
                            (uint64_t *)&g_clock_internal)) {
        g_clock_ok = true;
        g_clock_pending = clock_date != 0;
    } else {
        O2N_INFO("s2only: user clock function not recognised, live time travel off");
    }
    if (clock_date) {
        g_clock_target = days_from_civil((int64_t)(clock_date / 10000), (int)(clock_date / 100 % 100),
                                         (int)(clock_date % 100)) * 86400 + 12 * 3600;
        g_clock_tick0 = system_tick();
    }
    O2N_INFO("s2only: online events %s; game clock %s%04u-%02u-%02u%s; the console's user clock "
             "function %s",
             online ? "on" : "off", clock_date ? "from noon UTC of " : "the console's",
             clock_date / 10000, clock_date / 100 % 100, clock_date % 100,
             clock_date ? "" : " (no shift)", sdk->user_time ? "found" : "missing");
}

/* The game's clock with clock_date: noon of that day when the runtime
   started, then running on as time passes. */
static int64_t game_clock(void)
{
    return g_clock_target + (int64_t)((system_tick() - g_clock_tick0) / TICK_HZ);
}

typedef uint32_t (*S2TimeFn)(int64_t *);

static uint32_t g_nifm_ip;

void o2n_s2_nifm_set_ip(uint32_t ip)
{
    __atomic_store_n(&g_nifm_ip, ip, __ATOMIC_RELAXED);
}

bool o2n_s2_nifm_available(void)
{
    FIRST("nn::nifm::IsNetworkAvailable: yes (online events)");
    return true;
}

uint32_t o2n_s2_nifm_address(uint32_t *out)
{
    uint32_t ip = __atomic_load_n(&g_nifm_ip, __ATOMIC_RELAXED);
    if (ip != 0) {
        FIRST("nn::nifm::GetCurrentPrimaryIpAddress: console IP (LAN / online)");
        *out = ip;
        return 0;
    }
    FIRST("nn::nifm::GetCurrentPrimaryIpAddress: 192.0.2.2 (offline placeholder)");
    *out = 0x020000C0u; /* 192.0.2.2 (RFC 5737), network order */
    return 0;
}

uint32_t o2n_s2_ntc_result(void *task)
{
    (void)task;
    FIRST("nn::time network clock check: succeeded (online events)");
    return 0;
}

uint32_t o2n_s2_bcat_result(const void *progress)
{
    (void)progress;
    FIRST("nn::bcat delivery cache sync: synced, the cache stays empty (online events)");
    return 0;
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
    FIRST("nn::bcat::MountDeliveryCacheStorage: the gift folder read at boot");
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

bool o2n_s2_clock_live(void)
{
    return g_clock_ok;
}

/* The console's own user time (the original SDK function's answer). */
static uint32_t console_time(int64_t *out)
{
    uint64_t g = g_clock_slot ? *(volatile uint64_t *)(uintptr_t)g_clock_slot : 0;
    return o2n_s2_clock_base(g, g_clock_internal, out);
}

/* The offset in force. With a slower clock (Longer days) it changes as time
   passes: the game's time now minus the console's. */
int64_t o2n_s2_clock_offset(void)
{
    int64_t t = 0;
    bool have = g_clock_internal && console_time(&t) == 0;
    return o2n_s2_rate_offset_now(&g_clock, have, t);
}

void o2n_s2_set_clock_offset(int64_t seconds)
{
    __atomic_store_n(&g_clock_pending, false, __ATOMIC_RELAXED);
    int64_t t = 0;
    bool have = g_clock_internal && console_time(&t) == 0;
    o2n_s2_rate_offset(&g_clock, seconds, have, t);
    O2N_INFO("s2only: game clock offset now %lld s", (long long)seconds);
}

/* Longer days: the game's clock runs at 100 / percent of
   the console's speed from now on (100: normal speed), starting from the
   game's time now, so nothing jumps; switching back to 100 keeps the time the
   game reached (as an offset). False when the live clock is off (the SDK's
   user clock function was not recognised) or the console's time is not
   known yet. Any thread; every change is logged. */
bool o2n_s2_set_clock_rate(uint32_t percent)
{
    int64_t t = 0;
    if (!g_clock_ok || !g_clock_internal || console_time(&t) != 0) {
        return false;
    }
    int64_t v = o2n_s2_rate_set(&g_clock, t, percent);
    O2N_INFO("s2only: game clock speed now 100/%u (game time %lld, offset %lld s)", percent <= 100 ? 100u : percent,
             (long long)v, (long long)(v - t));
    return true;
}

uint32_t o2n_s2_clock_rate(void)
{
    return o2n_s2_rate_percent(&g_clock);
}

/* The console's own time in seconds (0 when the SDK's clock is not set up yet
   or the clock function was not recognised), for the mods (O2nModHost
   console_time). Any thread: the SDK's internal clock read is plain code. */
int64_t o2n_s2_console_now(void)
{
    int64_t t = 0;
    return g_clock_internal && console_time(&t) == 0 ? t : 0;
}

/* The game's time: the console's plus the offset, at the speed in force,
   never back while slower. The first read with clock_date turns "noon UTC of
   that day" into the starting offset. */
static uint32_t shifted_time(int64_t *out)
{
    uint32_t rc = console_time(out);
    if (rc != 0) {
        return rc;
    }
    if (__atomic_exchange_n(&g_clock_pending, false, __ATOMIC_RELAXED)) {
        o2n_s2_set_clock_offset(g_clock_target - *out);
    }
    *out = o2n_s2_rate_read(&g_clock, *out, true);
    return 0;
}

uint32_t o2n_s2_user_time(int64_t *out)
{
    if (g_clock_ok) {
        FIRST("nn::time user clock: the console's time plus the game clock offset");
        return shifted_time(out);
    }
    FIRST("nn::time user clock: the game's clock (clock_date)");
    *out = game_clock();
    return 0;
}

uint32_t o2n_s2_net_time(int64_t *out)
{
    if (g_clock_ok) {
        FIRST("nn::time network clock: the user clock plus the game clock offset");
        return shifted_time(out);
    }
    if (g_clock_date) {
        *out = game_clock();
        return 0;
    }
    /* Online events only: the network clock as the user clock, whose SDK
       function is not replaced in this case. */
    FIRST("nn::time network clock: the user clock (online events)");
    return g_ev.user_time ? ((S2TimeFn)(uintptr_t)g_ev.user_time)(out) : S2_TIME_FAIL;
}

int64_t o2n_s2_net_now(void)
{
    int64_t t = 0;
    return o2n_s2_net_time(&t) == 0 ? t : 0;
}
