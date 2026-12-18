// SPDX-License-Identifier: GPL-3.0-or-later
// 2026-12-17: Y twice within 3 s on the remaining-time screen skips in place (check_approve/do_skip below); the Time tab row is gone.
// Switch port only (no upstream game-layer counterpart): remembers when the building the player checked last will be done (2026-12-16, owner:
// "when checking remaining time there should be an option to skip and complete; then it automatically time travels/reloads to the
// finished time"). Nothing in the game is changed here: the hook is inline and only reads. The Time tab (pkp_options_time.cpp) does the
// skip with its own time travel: the date rows go to a minute after the finish, and leaving the screen saves, goes to the title and
// continues at that time.
//
// What it relies on (main 3.0.0, SKIPBUILD.md):
//  * 0x4e2a80 builds the arguments of the "will be done at HH:MM" text. At its `bl 0xb779f4` (0x4e2b30, finish = start + length)
//    x21 is the building object.
//  * The building's vt+0x5c8 returns its build length in seconds (s0); obj+0x38 is the seconds built so far (a float the frame ticks
//    raise to now - start, and leave once it reaches the length). The build clock is the game's real-time clock, so moving the game
//    clock forward past the finish completes the build.
//  * Log only, for a later round: the key guide set the game shows within 10 s of that text (to put a Skip button on that screen).
#include "mods/pkp_skip_build.h"

#include <atomic>
#include <cmath>

#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "nxrt/clock.h"
#include "nxrt/log.h"
#include "ui/pkp_key_guide.h"

namespace nxrt::games::pkp::skip_build {
namespace {

constexpr const char* kTag = "pkp";
constexpr uint64_t kFinishText = 0x4e2b30;   // bl 0xb779f4 in 0x4e2a80 (x21 = the building)
constexpr uint64_t kVtLength = 0x5c8;        // building vt: () -> s0 build length, seconds
constexpr uint64_t kVtType = 0x5c0;          // building vt: () -> type id
constexpr uint64_t kElapsed = 0x38;          // f32 seconds built so far
constexpr float kMaxLength = 86400.0f;       // a length is under a day (the timer wraps once at most)
constexpr int64_t kGuideWindow = 10;         // seconds after the text in which key guide sets are logged

// Pad bits as pkp_save_now.cpp (libnx HidNpadButton order): Y is bit 3. Weak: without the runtime function nothing answers.
extern "C" uint64_t pkp_pad_buttons(void) __attribute__((weak));
constexpr uint32_t kPadY = 3;
constexpr uint64_t kTickHz = 19200000ull;          // the arm counter
constexpr uint64_t kOpenTicks = 20 * kTickHz;     // console testing: the text is built once when the screen opens; Y-Y counts for 20 s after it
constexpr uint64_t kApproveTicks = 3 * kTickHz;    // the second Y must come within 3 s

uint64_t ticks() {
    uint64_t t;
    // cntpct_el0 only: Horizon traps EL0 reads of cntvct_el0 (console testing).
    __asm__ volatile("mrs %0, cntpct_el0" : "=r"(t));
    return t;
}

using guest::ok;
using guest::rd;

struct State {
    uint64_t base = 0;
    std::atomic<int64_t> finish{0}, checked_at{0};
    std::atomic<bool> done{false}, online{false};
    std::atomic<uint32_t> type{0}, lines{0}, guide_lines{0};
    // Game thread only (the finish-text hook): the Y edge state and the approval window.
    uint64_t last_run = 0, first_press = 0;
    uint64_t text_at = 0, obj = 0;   // console testing fix: the finish text's last build and its building; the pad is polled per frame
    float length = 0.0f;
    bool sel_done = false, sel_online = false;
    bool prev_y = false;
} g;

// The in-place skip (SKIPBUILD.md section 6 options A+B): the building's seconds-built float to the length, and the record's start
// moved back so a reload or the next tick agrees. No clock change, no reload.
void do_skip(::Ctx* c, uint64_t obj, float length, bool online) {
    if (online && !(guest::call(c, g.base + layout::kIsHost, 0) & 1)) {
        NXLOG_I(kTag, "skip build: refused, Link Play and this console is not the host");
        return;
    }
    const uint64_t root = guest::deref(guest::deref(g.base + layout::kCharaStatusRoot));
    const uint8_t slot = guest::ok(obj + layout::kBuildSlot, 1) ? rd<uint8_t>(obj + layout::kBuildSlot) : 0xff;
    if (!root || slot >= layout::kBuildRecordCount || !guest::ok(root + layout::kDaytime, 4) ||
        !guest::ok(root + layout::kBuildRecords + slot * layout::kBuildRecordSize, layout::kBuildRecordSize)) {
        NXLOG_W(kTag, "skip build: refused, no build record (slot %u)", static_cast<unsigned>(slot));
        return;
    }
    const uint64_t rec = root + layout::kBuildRecords + slot * layout::kBuildRecordSize;
    if (!(rd<uint8_t>(rec + layout::kBuildRecordActive) & 1) || !rd<uint8_t>(rec + layout::kBuildRecordWorking)) {
        NXLOG_I(kTag, "skip build: refused, no builder working");
        return;
    }
    const float now = rd<float>(root + layout::kDaytime);
    float start = std::fmod(now - length + 86400.0f, 86400.0f);
    if (!(start >= 0.0f)) start = 0.0f;
    guest::wr<float>(rec + layout::kBuildRecordStart, start);
    guest::wr<float>(obj + layout::kBuildObjElapsed, length);
    NXLOG_I(kTag, "skip build: approved, finishing the building (slot %u, length %d s, start now %d s of the day)", static_cast<unsigned>(slot),
            static_cast<int>(length), static_cast<int>(start));
}

// Y pressed twice within 3 s while the remaining-time screen shows (the text hook ran within 0.5 s).
// console testing (owner: Y-Y did nothing): the finish text is built once when the building is inspected, so the pad was read once. Now
// on_finish_text only selects the building (select()) and game_frame polls the pad every frame for kOpenTicks after it.
void select(uint64_t obj, float length, bool done, bool online) {
    const uint64_t t = ticks();
    if (g.obj != obj || !g.text_at || t - g.text_at > kOpenTicks) { g.first_press = 0; g.prev_y = true; }   // a held Y is no press
    g.obj = obj; g.length = length; g.sel_done = done; g.sel_online = online; g.text_at = t;
}
void check_approve(::Ctx* c, uint64_t obj, float length, bool done, bool online) {
    const uint64_t t = ticks();
    const uint64_t pad = pkp_pad_buttons ? pkp_pad_buttons() : 0;
    const bool y = (pad >> kPadY) & 1;
    const bool edge = y && !g.prev_y;
    g.prev_y = y;
    if (!edge) return;
    if (!guest::ok(obj, kElapsed + 4)) { g.text_at = 0; return; }
    if (done) { NXLOG_I(kTag, "skip build: refused, the building is already done"); g.first_press = 0; return; }
    if (online && !(guest::call(c, g.base + layout::kIsHost, 0) & 1)) {
        NXLOG_I(kTag, "skip build: refused, Link Play and this console is not the host");
        g.first_press = 0;
        return;
    }
    if (!g.first_press || t - g.first_press > kApproveTicks) {
        g.first_press = t;
        NXLOG_I(kTag, "skip build: Y once, press Y again within 3 s to finish");
        return;
    }
    g.first_press = 0;
    do_skip(c, obj, length, online);
    g.text_at = 0;   // one skip per inspection
}

void on_finish_text(::Ctx* c, uint64_t, void*) {
    const uint64_t obj = c->x[21];
    if (!guest::ok(obj, kElapsed + 4)) return;
    const uint64_t vt = rd<uint64_t>(obj);
    if (!guest::ok(vt + kVtLength, 8)) return;
    ::Ctx after;
    guest::call_nf<1, 0>(c, rd<uint64_t>(vt + kVtLength), {obj}, {}, &after);
    const float length = after.v[0].f[0];
    const float built = rd<float>(obj + kElapsed);
    const uint32_t type = static_cast<uint32_t>(guest::call(c, rd<uint64_t>(vt + kVtType), obj) & 0xffff);
    const int64_t console = nxrt::clock::console_now();
    if (!(length > 0.0f && length < kMaxLength) || !(built >= 0.0f) || !console) {
        if (g.lines.fetch_add(1, std::memory_order_relaxed) < 20)
            NXLOG_W(kTag, "skip build: building type %u not read (length %d s, built %d s, console time %s)", type, static_cast<int>(length),
                    static_cast<int>(built), console ? "known" : "unknown");
        return;
    }
    const int64_t left = built >= length ? 0 : static_cast<int64_t>(length - built) + 1;
    const int64_t now = console + nxrt::clock::offset();
    const bool online = guest::call(c, g.base + layout::kIsOnline, 0) & 1;
    // The text is built more than once while it shows: log a building once (its finish moves by a second at most between builds).
    const int64_t was = g.finish.load(std::memory_order_relaxed);
    const bool same = g.type.load(std::memory_order_relaxed) == type && (left ? was - (now + left) <= 1 && (now + left) - was <= 1
                                                                              : g.done.load(std::memory_order_relaxed));
    g.finish.store(now + left, std::memory_order_relaxed);
    g.done.store(left == 0, std::memory_order_relaxed);
    g.online.store(online, std::memory_order_relaxed);
    g.type.store(type, std::memory_order_relaxed);
    g.checked_at.store(console, std::memory_order_release);
    select(obj, length, left == 0, online);
    if (!same && g.lines.fetch_add(1, std::memory_order_relaxed) < 60)
        NXLOG_I(kTag, "skip build: checked building type %u: length %d s, built %d s, %lld s left%s", type, static_cast<int>(length),
                static_cast<int>(built), static_cast<long long>(left), online ? " (Link Play)" : "");
}

// Log only: which key guide set that screen shows, so a later round can add a Skip button there.
void set_taken(::Ctx*, uint64_t widget, uint32_t set) {
    const int64_t at = g.checked_at.load(std::memory_order_acquire), now = nxrt::clock::console_now();
    if (!at || !now || now - at > kGuideWindow) return;
    if (g.guide_lines.fetch_add(1, std::memory_order_relaxed) < 30)
        NXLOG_I(kTag, "skip build: key guide 0x%llx took set %u, %lld s after the finish text", static_cast<unsigned long long>(widget), set,
                static_cast<long long>(now - at));
}

// Log only (PKP2NX-TIME-01 R2 probes, 2026-12-17; INSTANTBUILD.md): the building check's reason code (vt+0x840's w0 at
// 0x925cfc, x21 the building; 0 = may start) and the state-6 check result (w0 bit 0 at 0x923d94). Nothing is changed.
constexpr uint64_t kReasonSite = 0x925cfc, kCheckSite = 0x923d94;
std::atomic<uint32_t> g_probe_lines{0};
void on_reason(::Ctx* c, uint64_t, void*) {
    if (g_probe_lines.fetch_add(1, std::memory_order_relaxed) < 40)
        NXLOG_I(kTag, "build check: reason code %u (building 0x%llx, kind %u)", static_cast<unsigned>(c->x[0] & 0xff),
                static_cast<unsigned long long>(c->x[21]),
                guest::ok(c->x[21] + 0x60, 2) ? static_cast<unsigned>(rd<uint8_t>(c->x[21] + 0x62)) : 0u);
}
void on_check(::Ctx* c, uint64_t, void*) {
    if (g_probe_lines.fetch_add(1, std::memory_order_relaxed) < 40)
        NXLOG_I(kTag, "build check: start allowed %u (building 0x%llx)", static_cast<unsigned>(c->x[0] & 1),
                static_cast<unsigned long long>(c->x[19]));
}

// Log only (kit screen probes, INSTANTBUILD.md section 5.5, 2026-12-17): what the kit screen compares when Start is pressed.
// 0x1168aa4 `cmp x8, x9`: x8 = the deposited list count [+0x11e8], x9 = the recipe's unit sum [+0x1228], x19 = the screen.
// 0x116d904 `and w0, w0, #1`: the second Start check's result. 0x9153e0 `ldrb w8, [x19,#0x56]`: w0 = 0xb77918's result,
// x19 = the kit object (+0x55 state, +0x56, +0x60). Logged when the values change, at most 40 lines in all.
constexpr uint64_t kKitCountSite = 0x1168aa4, kKitCheck2Site = 0x116d904, kKitStartSite = 0x9153e0;
std::atomic<uint32_t> g_kit_lines{0};
std::atomic<uint64_t> g_kit_last{~0ull};
bool kit_once(uint64_t key) {
    if (g_kit_last.exchange(key, std::memory_order_relaxed) == key) return false;
    return g_kit_lines.fetch_add(1, std::memory_order_relaxed) < 40;
}
void on_kit_count(::Ctx* c, uint64_t, void*) {
    if (kit_once((1ull << 60) ^ (c->x[8] << 20) ^ c->x[9]))
        NXLOG_I(kTag, "kit screen: deposited count %lld, recipe needs %lld (screen 0x%llx)", static_cast<long long>(c->x[8]),
                static_cast<long long>(c->x[9]), static_cast<unsigned long long>(c->x[19]));
}
void on_kit_check2(::Ctx* c, uint64_t, void*) {
    if (kit_once((2ull << 60) ^ (c->x[0] & 1)))
        NXLOG_I(kTag, "kit screen: second Start check %u", static_cast<unsigned>(c->x[0] & 1));
}
void on_kit_start(::Ctx* c, uint64_t, void*) {
    const uint64_t o = c->x[19];
    const bool ok = guest::ok(o + 0x55, 0x10);
    const unsigned st = ok ? rd<uint8_t>(o + 0x55) : 0, b56 = ok ? rd<uint8_t>(o + 0x56) : 0, b60 = ok ? rd<uint8_t>(o + 0x60) : 0;
    if (kit_once((3ull << 60) ^ ((c->x[0] & 1) << 24) ^ (st << 16) ^ (b56 << 8) ^ b60))
        NXLOG_I(kTag, "kit start: arm result %u, kit 0x%llx state %u +0x56 %u +0x60 %u", static_cast<unsigned>(c->x[0] & 1),
                static_cast<unsigned long long>(o), st, b56, b60);
}

void game_frame(::Ctx* c) {
    if (!g.text_at) return;
    if (ticks() - g.text_at > kOpenTicks) { g.text_at = 0; g.first_press = 0; return; }
    check_approve(c, g.obj, g.length, g.sel_done, g.sel_online);
}

void install(const FeatureInstall& in) {
    g.base = in.base;
    in.hooks.add_inline(in.base + kKitCountSite, &on_kit_count);
    in.hooks.add_inline(in.base + kKitCheck2Site, &on_kit_check2);
    in.hooks.add_inline(in.base + kKitStartSite, &on_kit_start);
    in.hooks.add_inline(in.base + kReasonSite, &on_reason);
    // kCheckSite (0x923d94) is a tbz: the hook engine cannot move a branch (console testing), so only the reason probe is armed.
    (void)&on_check; (void)kCheckSite;
    const bool a = in.hooks.add_inline(in.base + kFinishText, &on_finish_text);
    key_guide::add({.name = "skip build", .set_taken = &set_taken});
    NXLOG_I(kTag, "skip build: finish-time hook %s (read only; the Time tab does the skip)", a ? "on" : "FAILED");
}

}  // namespace

Last last() {
    Last l;
    if (!g.checked_at.load(std::memory_order_acquire)) return l;
    l.finish = g.finish.load(std::memory_order_relaxed);
    l.done = g.done.load(std::memory_order_relaxed);
    l.online = g.online.load(std::memory_order_relaxed);
    l.type = g.type.load(std::memory_order_relaxed);
    return l;
}

extern const Feature kSkipBuildFeature;
const Feature kSkipBuildFeature = {.name = "skip_build", .install = &install, .game_frame = &game_frame};

}  // namespace nxrt::games::pkp::skip_build
