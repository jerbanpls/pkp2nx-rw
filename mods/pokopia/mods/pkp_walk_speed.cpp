// SPDX-License-Identifier: GPL-3.0-or-later
// Faster walking (for PKP1.3-pre2; a Testing tab row): the local player walks and runs faster on the ground.
// [pkp] walk_speed, percent: 100 (the game's own, the default) to 200. Read from the 3.0.0 code only; not run on a console yet.
//
// How the game moves a character on the ground (main 3.0.0, static reading):
//  * 0x75d670 (x0 = the movement object, x1 = the movement controller) is the per-frame movement code. It is the 3.0.0 copy of
//    2.0.1a's 0x6daf30, the code pkp_jump.cpp's write traps saw adding the air moves: its three controller adds (virtual +0x40,
//    0x790364) sit at the same offsets plus 0x1c (0x75e12c, 0x75e2d0, 0x75e310).
//  * The ground move is built before those: s8 = movement object + 0x2c times a record's + 8 (the speed the walk or run gives),
//    then, unless the movement object's flags (+0x58) have bit 48 set (a move to a set point, as in a scripted walk: that path skips
//    it), times the character's own speed factor, the float at character + 0x25c0 (read by 0x2a5a1c, call at 0x75d990; the game sets
//    it to 1.0 at 0x2a2ac8 and from its tables at 0x2942f8 / 0x2944f8). The fmul at 0x75d994 applies it; x22 is the character.
//    The move (0, 0, s8) is turned to the facing and added to the controller at 0x75df84; the controller's own update then moves
//    the character there (0x7991e8 records the step, 0x799200 sets the position).
//
// One mid hook at 0x75d994: for the local player ([main + kPlayerManager] + kManagerPlayer), on the ground (body flag bit 3 clear,
// as pkp_jump.cpp reads it), with Testing on and no Link Play session (game state + kStateSession bit 0 clear), it multiplies s0 (the
// character's speed factor, just read) by walk_speed / 100 before the game uses it. The factor in memory is not written, so the
// game's own speed effects stay as they are and the value goes back to the game's at once when the row is set to Game's own.
// The animation plays at its own rate (the feet may slide at high values). Other characters and scripted walks are untouched.
// Link Play: off. A visitor's position reaches the other console through the game's own sync, which was not read; until a test
// shows it is safe, the hook does nothing while a session is open (host and visitor alike).
#include "mods/pkp_walk_speed.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "core/pkp_settings.h"

#include "nxrt/log.h"

namespace nxrt::games::pkp {
namespace {

constexpr const char* kTag = "pkp";
#if PKP_GAME_BUILD == 300
constexpr uint64_t kSpeedFactorUse = M(0x75d994);   // fmul s8, s8, s0: s0 = character + 0x25c0, x22 = the character
constexpr uint64_t kBody = V300(0x19c8ull, 0x18a8ull), kBodyFlags = 0xb8;   // as pkp_jump.cpp
constexpr uint64_t kAirborne = 0x8;
constexpr int kMaxPercent = 200;
#endif

#if PKP_GAME_BUILD == 300
uint64_t g_base;
bool g_said;
// What the hook saw, for the log: one line when it first runs, one when the setting or Testing changes, one per refusal reason.
bool g_reached;
int g_seen = -1;
uint8_t g_refused;

void refused(uint8_t bit, const char* why) {
    if (g_refused & bit) return;
    g_refused |= bit;
    NXLOG_I(kTag, "faster walking: not applied for the player: %s", why);
}

int hook_speed_factor(::Ctx* c, uint64_t, void*) {
    const int pct = settings::get_int(settings::Key::WalkSpeed);
    const bool testing = settings::get_bool(settings::Key::Testing);
    if (!g_reached) {
        g_reached = true;
        NXLOG_I(kTag, "faster walking: the ground move code runs (hook reached)");
    }
    if (const int seen = testing ? pct : -pct; seen != g_seen) {
        g_seen = seen;
        NXLOG_I(kTag, "faster walking: setting %d%%, Testing %s", pct, testing ? "on" : "off");
    }
    if (pct <= 100 || !testing) return 0;
    const uint64_t ch = c->x[22];
    const uint64_t mgr = guest::deref(g_base + layout::kPlayerManager);
    if (!mgr || !ch) {
        refused(1, "the player manager or the character was not found");
        return 0;
    }
    if (ch != guest::deref(mgr + layout::kManagerPlayer)) return 0;   // another character: left alone, not logged
    const uint64_t state = guest::deref(g_base + layout::kGameState);
    uint8_t session = 1;
    // Link Play is bit 0 only, as the game's own IsOnline (layout::kIsOnline) and pkp_cheats.cpp's offline_now read it: other bits
    // of this byte are set in single player too (Lite, 2026-12-20: the whole byte refused every frame offline).
    if (!state || !guest::read(state + layout::kStateSession, session) || (session & 1)) {   // Link Play: the game's own speed
        if (state) {
            if (!(g_refused & 2)) NXLOG_I(kTag, "faster walking: session byte 0x%02x", session);
            refused(2, "a Link Play session is open (or its flag was not read)");
        } else {
            refused(2, "the game state was not found");
        }
        return 0;
    }
    const uint64_t body = guest::deref(ch + kBody);
    uint64_t flags = 0;
    if (!body || !guest::read(body + kBodyFlags, flags)) {
        refused(4, "the body flags were not read");
        return 0;
    }
    if (flags & kAirborne) return 0;   // in the air: pkp_jump.cpp's business
    const float f = c->v[0].f[0];
    if (!__builtin_isfinite(f)) {
        refused(8, "the game's speed factor is not a number");
        return 0;
    }
    c->v[0].f[0] = f * static_cast<float>(pct > kMaxPercent ? kMaxPercent : pct) / 100.0f;
    if (!g_said) {
        g_said = true;
        NXLOG_I(kTag, "faster walking: %d%% (the game's factor %ld.%02ld)", pct, NXF2(f));
    }
    return 0;
}

#endif

// Only on game 3.0.0 (its address has no 2.0.1a counterpart; the 2.0.1a build leaves the feature out, as text speed does).
void install(const FeatureInstall& in) {
#if PKP_GAME_BUILD != 300
    (void)in;
    NXLOG_I(kTag, "faster walking: only on game 3.0.0, not installed");
    return;
#else
    g_base = in.base;
    in.hooks.add_mid(in.base + kSpeedFactorUse, &hook_speed_factor);
    NXLOG_I(kTag, "faster walking: %d%% (mid hook main+0x%llx)", settings::get_int(settings::Key::WalkSpeed),
            static_cast<unsigned long long>(kSpeedFactorUse));
#endif
}

}  // namespace

const Feature kWalkSpeedFeature = {.name = "walk_speed", .install = &install};

}  // namespace nxrt::games::pkp
