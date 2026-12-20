// SPDX-License-Identifier: GPL-3.0-or-later
// Longer days (for PKP1.3-pre2; a Testing tab row): the in-game day lasts 1.5, 2 or 3 times as long.
// [pkp] day_length, percent of a normal day: 100 (the game's own, the default) to 300. Read from the 3.0.0 code; not run on a console.
//
// How the game keeps its time of day (main 3.0.0, static reading):
//  * It never counts the time itself. Each frame the clock function (about 0x20fb00..0x210124) builds a calendar from nn::time
//    (0x126f154: StandardNetworkSystemClock::GetCurrentTime, StandardUserSystemClock as the fallback, then ToCalendarTime), takes
//    the difference to the game's saved date and time (0x12711f0, call at 0x20fdc0) and adds it to the seconds of the day at
//    Root + 0x1400b04 (0x20ffd8); whole days crossed go to the day counter Root + 0x1400b00 (0x2110d8, call at 0x21000c). A
//    difference below zero (clock set back) puts the calendar time there directly (0x20fdd0..0x20fdec). A step of more than
//    600 s takes the game's "time skipped" branch (0x20fecc..0x20ff0c). No tick or frame time is mixed in.
//  * The runtime answers both nn::time clocks itself (src/runtime/s2only.c, the time travel offset of the Time tab). So a slower
//    clock there slows everything that follows the game's time: sky, day counter, building timers, all alike.
//
// What this does: nothing in game memory. Each frame (the game_frame tick, game thread) it works out the speed wanted
// (day_length::wanted: the setting while Testing is on, a world is loaded and no Link Play session is open; else 100) and, when it
// differs from the runtime's, asks the runtime (nxrt::clock::set_rate). The runtime starts the slower clock from the game's time at
// that moment and never hands the game an earlier time than it already did (include/o2n/s2clock.h), so the game sees one-second
// steps forward, just fewer of them: no jump, no step back, never the "time skipped" branch. Back to 100 (the row at Game's own,
// Testing off, the title, Link Play) keeps the time the game reached: the difference to the console stays as the time travel offset
// (the Time tab shows it; its Back to real time catches up, forward, through its save and reload).
// Building timers count now - start (plus a day when now is smaller), so they stay safe: now only moves forward. They take longer
// in real time, like everything else on the game's clock. Link Play: both consoles must share one clock, so normal speed there.
// Not kept over a restart of PKP2NX (as the Time tab's travel): the game's clock then catches up with the console, forward, as after
// time away from the game.
#include "mods/pkp_day_length.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "core/pkp_settings.h"

#include "nxrt/clock.h"
#include "nxrt/log.h"

namespace nxrt::games::pkp::day_length {
namespace {

constexpr const char* kTag = "pkp";
constexpr uint64_t kGameMgrPermissions = V300(0xacull, 0x8cull);   // game manager (layout::kGameState): 0 at the title, as the cheats

uint64_t g_base;
bool g_said_no_clock;     // game thread only
int g_wait;               // game thread only: frames before asking again after the runtime said no
constexpr int kRetryFrames = 60;

void game_frame(::Ctx* c) {
    const bool testing = settings::get_bool(settings::Key::Testing);
    const int setting = settings::get_int(settings::Key::DayLength);
    bool in_world = false, online = false;
    if (testing && setting > 100) {   // nothing to read while the row is at Game's own
        const uint64_t mgr = guest::deref(g_base + layout::kGameState);
        uint32_t permissions = 0;
        uint8_t session = 1;
        in_world = mgr && guest::read(mgr + kGameMgrPermissions, permissions) && permissions;
        // Link Play: bit 0 only, as the game's IsOnline reads it (other bits are set in single player; see pkp_walk_speed.cpp).
        online = !in_world || !guest::read(mgr + layout::kStateSession, session) || (session & 1) ||
                 (guest::call(c, g_base + layout::kIsOnline, 0) & 1);
    }
    const uint32_t want = wanted(testing, setting, in_world, online);
    const uint32_t now = nxrt::clock::rate();
    if (want == now) { g_wait = 0; return; }
    if (g_wait > 0) { --g_wait; return; }   // the runtime said no: ask again in about two seconds, not every frame
    if (nxrt::clock::set_rate(want)) {
        g_said_no_clock = false;
        NXLOG_I(kTag, "longer days: the day now lasts %u%% (Testing %s, setting %d, %s)", want, testing ? "on" : "off", setting,
                online ? (in_world ? "Link Play" : "no world") : "in a world");
        return;
    }
    g_wait = kRetryFrames;
    if (!g_said_no_clock) {
        g_said_no_clock = true;
        NXLOG_W(kTag, "longer days: the runtime's live clock is off or not ready: the day keeps its length");
    }
}

void install(const FeatureInstall& in) {
    g_base = in.base;
    NXLOG_I(kTag, "longer days: %d%% (the runtime's clock %s)", settings::get_int(settings::Key::DayLength),
            nxrt::clock::rate_available() ? "can run slower" : "has no speed control");
}

}  // namespace

const Feature kDayLengthFeature = {.name = "day_length", .install = &install, .game_frame = &game_frame};

}  // namespace nxrt::games::pkp::day_length
