// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// Bugs of game 3.0.0 itself, fixed for everybody: always on, no switch, and nothing here writes to the save. The mods are only
// installed on 3.0.0 (pkp_mods.cpp), so a later version of the game, which has its own fixes, never gets these.
//
// The snowflake party cooking pot. Nobody could cook at it before the request for the ordinary party cooking pot was done, although the
// two have nothing to do with each other. The game asks for that request twice in its cooking station: before it shows the prompt, and
// when A is pressed. Both questions are answered with yes for the snowflake pot. The ordinary pot still waits for its request, and what
// the game says about Cloud Islands comes after these two questions and stays.
//
// The English text of the 100,000-point photo challenge says 10,000. The game counts to 100,000, as its other languages say. The text is
// corrected where the game looks up a challenge's title and description, in a copy; the game's own text is not touched.
#include <atomic>
#include <cstdint>
#include <cstring>

#include "core/pkp_feature.h"
#include "core/pkp_game_version.h"
#include "core/pkp_guest.h"
#include "nxrt/log.h"

namespace nxrt::games::pkp {
namespace {

constexpr const char* kTag = "game_fixes";

constexpr uint64_t kPotPromptAsks = M(0x9193c0);    // bl "is this request done"; the station is in x20
constexpr uint64_t kPotPressedAsks = M(0x9185dc);   // the same; the station is in x19
constexpr uint64_t kIsSnowflakePot = M(0x922228);   // (station) -> bit 0

uint64_t g_base = 0;
std::atomic<uint32_t> g_pot_logs{0};

int pot(::Ctx* c, uint64_t station, const char* when) {
    if (!(guest::call(c, g_base + kIsSnowflakePot, station) & 1)) return 0;
    c->x[0] = 1;
    // The prompt is asked for every frame somebody stands there.
    if (g_pot_logs.fetch_add(1, std::memory_order_relaxed) < 4) NXLOG_I(kTag, "snowflake party cooking pot (%s): open without the request", when);
    return 1;
}
int h_pot_prompt(::Ctx* c, uint64_t, void*) { return pot(c, c->x[20], "prompt"); }
int h_pot_pressed(::Ctx* c, uint64_t, void*) { return pot(c, c->x[19], "A pressed"); }

// ---------------------------------------------------------------- the photo challenge's text
constexpr uint64_t kChallengeTextA = M(0xb183b0);   // the end of either lookup, x0 = the text (UTF-8), w19 = the challenge
constexpr uint64_t kChallengeTextB = M(0xb1845c);
constexpr uint32_t kPhotoChallenge = 778;
constexpr char kWrong[] = "10,000", kRight[] = "100,000";

struct Corrected {
    std::atomic<uint64_t> from{0};   // the game's text that `text` was made from
    char text[512];
};
Corrected g_challenge[2];

void h_challenge_text(::Ctx* c, uint64_t, void* user) {
    if (static_cast<uint32_t>(c->x[19]) != kPhotoChallenge) return;
    Corrected& out = *static_cast<Corrected*>(user);
    const uint64_t from = c->x[0];
    if (!from) return;
    if (out.from.load(std::memory_order_acquire) != from) {
        char text[sizeof out.text - 1];   // room for the one character more
        size_t n = 0;
        while (n < sizeof text && guest::read(from + n, text[n]) && text[n]) ++n;
        if (n == sizeof text || !guest::ok(from + n, 1)) return;
        const char* const at = std::strstr(text, kWrong);
        if (!at) return;
        const size_t before = static_cast<size_t>(at - text);
        std::memcpy(out.text, text, before);
        std::memcpy(out.text + before, kRight, sizeof kRight - 1);
        std::memcpy(out.text + before + sizeof kRight - 1, at + sizeof kWrong - 1, n + 1 - before - (sizeof kWrong - 1));
        out.from.store(from, std::memory_order_release);
        NXLOG_I(kTag, "photo challenge %u: its text says %s now", kPhotoChallenge, kRight);
    }
    c->x[0] = reinterpret_cast<uint64_t>(out.text);
}

void install(const FeatureInstall& in) {
    g_base = in.base;
    in.hooks.add_inline(in.base + kChallengeTextA, &h_challenge_text, &g_challenge[0]);
    in.hooks.add_inline(in.base + kChallengeTextB, &h_challenge_text, &g_challenge[1]);
    in.hooks.add_call(in.base + kPotPromptAsks, &h_pot_prompt);
    in.hooks.add_call(in.base + kPotPressedAsks, &h_pot_pressed);
}

}  // namespace

extern const Feature kGameFixesFeature;
const Feature kGameFixesFeature = {.name = "game_fixes", .install = &install};

}  // namespace nxrt::games::pkp
