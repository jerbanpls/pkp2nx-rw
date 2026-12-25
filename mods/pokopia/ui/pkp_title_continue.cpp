// SPDX-License-Identifier: GPL-3.0-or-later
// Ported to the Switch (Ounce2NX mod hooks) from upstream game-layer's world/shared/pkp_world_title.cpp (the title skip); changes marked "Switch port".
// After our own Save and Quit (time travel, skip build), the title continues the save with no press, as a press of A would.
//
// What it relies on (main 3.0.0; the same layout as 2.0.1a):
//  * The save load sequence (kind 1 of 0x1281800) reads the title's answer in its state 7 through the getter 0xb6b53c (its only
//    caller, 0x261f1c), and stays there while the answer is -1. The getter finds the title object as title_object() does: the UI list of
//    *(main + kUiOwner), entry kTitleClass, two pointers in; the answer is u32 +kTitleResult.
//  * The title waits for a press while its input is on (+kTitleInput), its state is 1 (+kTitleState) and its answer is still -1. 1 is
//    "continue" (state 9 of the sequence then loads the save: GM+104 = 0x1ffffffff, then the world load, kind 3).
//  * The game stores the answer together with state kTitleClosed through kTitleSetState, which also hides the title's key guide.
//  * 0x10848b0 (kTitleNameMissing) bit 0: the player has no name yet; the title then goes to the name entry, which is left to the player.
// Switch port: armed by save_now::save_and_quit() and, with "Skip the title" on, for the first title of a run; each time for one title,
// not for every title as on the world server.
#include "ui/pkp_title_continue.h"

#include <atomic>

#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "core/pkp_settings.h"
#include "nxrt/log.h"

namespace nxrt::games::pkp::title_continue {
namespace {

constexpr const char* kTag = "pkp";
constexpr uint32_t kWaiting = 1, kNoResult = 0xffffffffu, kContinue = 1;
constexpr int kNoDeadline = 0x7fffffff;  // the run's first title: the start takes as long as it takes
constexpr int kArmedFrames = 30 * 180;   // about 3 minutes of game frames: the save and the way to the title take far less

namespace L = layout;

uint64_t g_base = 0;
std::atomic<int> g_armed{0};             // game frames left while armed (0 = off)
std::atomic<uint32_t> g_waits{0};

uint64_t title_object() {
    const uint64_t owner = guest::rd<uint64_t>(g_base + L::kUiOwner);
    if (!guest::ok(owner, L::kUiCount + 8)) return 0;
    const uint64_t list = guest::rd<uint64_t>(owner + L::kUiList);
    const uint64_t count = guest::rd<uint64_t>(owner + L::kUiCount);
    const uint64_t index = count > L::kTitleClass ? L::kTitleClass : 0;
    if (!guest::ok(list + index * 8, 8)) return 0;
    const uint64_t entry = guest::rd<uint64_t>(list + index * 8);
    if (!guest::ok(entry, 8)) return 0;
    const uint64_t holder = guest::rd<uint64_t>(entry);
    if (!guest::ok(holder, 16) || !guest::rd<uint64_t>(holder + 8)) return 0;
    const uint64_t inner = guest::rd<uint64_t>(holder);
    if (!guest::ok(inner, 8)) return 0;
    const uint64_t obj = guest::rd<uint64_t>(inner);
    return guest::ok(obj, L::kTitleInput + 1) ? obj : 0;
}

// Entry of the title's answer getter (game thread, every frame of the sequence's state 7).
int on_title_result(::Ctx* c, uint64_t, void*) {
    if (!g_base || g_armed.load(std::memory_order_acquire) <= 0) return 0;
    const uint64_t obj = title_object();
    if (!obj) return 0;
    const uint8_t input = guest::rd<uint8_t>(obj + L::kTitleInput);
    const uint32_t state = guest::rd<uint32_t>(obj + L::kTitleState), result = guest::rd<uint32_t>(obj + L::kTitleResult);
    if (!input || state != kWaiting || result != kNoResult) {
        if (g_waits.fetch_add(1, std::memory_order_relaxed) % 60 == 0)
            NXLOG_I(kTag, "title continue: the title is not ready yet (input %u, state %u, answer 0x%x)", input, state, result);
        return 0;
    }
    g_armed.store(0, std::memory_order_release);
    if (guest::call(c, g_base + L::kTitleNameMissing, 0) & 1) {
        NXLOG_W(kTag, "title continue: the player has no name yet: the title waits for a press (the name entry comes first)");
        return 0;
    }
    guest::wr<uint32_t>(obj + L::kTitleResult, kContinue);
    guest::call(c, g_base + L::kTitleSetState, obj, L::kTitleClosed);   // else its "(-) Settings" stays on screen in the world
    NXLOG_I(kTag, "title continue: past the title with no press (the save continues)");
    return 0;
}

void game_frame(::Ctx*) {
    if (int a = g_armed.load(std::memory_order_relaxed); a > 0 && a != kNoDeadline && g_armed.compare_exchange_strong(a, a - 1) && a == 1)
        NXLOG_W(kTag, "title continue: no title within about 3 minutes: disarmed (a later title waits for a press)");
}

void install(const FeatureInstall& in) {
    g_base = in.base;
    const bool a = in.hooks.add_entry(in.base + L::kTitleResultGetter, &on_title_result);
    const bool first = settings::get_bool(settings::Key::TitleSkip);
    if (first) g_armed.store(kNoDeadline, std::memory_order_release);
    NXLOG_I(kTag, "title continue: title answer hook %s (armed by our own reload%s)", a ? "on" : "FAILED", first ? " and for the first title: Skip the title is on" : "");
}

}  // namespace

void arm() {
    g_waits.store(0, std::memory_order_relaxed);
    g_armed.store(kArmedFrames, std::memory_order_release);
    NXLOG_I(kTag, "title continue: armed: the next title continues the save by itself");
}

void disarm() { g_armed.store(0, std::memory_order_release); }

extern const Feature kTitleContinueFeature;
const Feature kTitleContinueFeature = {.name = "title_continue", .install = &install, .game_frame = &game_frame};

}  // namespace nxrt::games::pkp::title_continue
