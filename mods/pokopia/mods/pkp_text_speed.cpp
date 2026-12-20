// SPDX-License-Identifier: GPL-3.0-or-later
// Switch-only. "Text speed" (Settings > Testing, PKP1.3-pre2).
//
// How the game reveals message text (game 3.0.0, read from the code, static only):
//   The text object (0x1f18 bytes, made by 0xf8d5e4, its frame 0xf8ad20 reached through 0xf8d474) keeps f32 +0x208, the letters
//   shown so far (a fraction carried from frame to frame), and f32 +0x200, the letters it adds per frame. At the top of every frame
//   0xf8ad20 calls 0xf8b104, which works the rate out afresh: the game's per-language value (the parameter table at
//   *(main + 0x3852568) + 0x18, +0xc0 + language * 4, in hundredths; the language is main + 0x3852570), times a float the game
//   looks up through main + 0x36e3e38 (1.0 without it; not identified), or 0 while the reveal is held (byte +0x1f0f), times the
//   game's own hurry factor while byte +0x1f0e is set (+0xbc of the table). It stores the product with "str s0, [x19, #0x200]" at
//   0xf8b254. The reveal 0xf8b280 (called in state 3) then adds +0x200 times the frame step (main + 0x3640440, 1.0 in the image)
//   to +0x208 and puts out the letters between the old and the new whole count, stopping early at a pause tag (+0x20c) or the
//   end of the box.
//
// The mod: an inline hook on that store multiplies s0 by the chosen factor before it is written. The rate is rebuilt every frame,
// so nothing builds up and Game's own (or Testing off) is the game's value untouched. A held reveal (rate 0) stays held. Pause tags,
// page ends and the wait for the button press are other states of the same object and are not touched: no message is skipped.
// Only this console's drawing changes: the hook reads and writes no game memory, the code around it sends nothing (static reading).
// "Instant" is a large factor (x100), not a jump to the end: the reveal's own loop puts out many letters in one frame (it is built
// for more than one letter a frame), so the game's per-letter steps still run. Not verified on a console.
#include "mods/pkp_text_speed.h"

#include "core/pkp_game_version.h"   // PKP_GAME_BUILD: without it the #if below reads 0 and the hook is never built
#include "core/pkp_settings.h"
#include "nxrt/log.h"

namespace nxrt::games::pkp::text_speed {
namespace {

constexpr const char* kTag = "pkp";
constexpr float kFactors[] = {1.0f, 2.0f, 4.0f, 100.0f};   // Game's own, Fast, Faster, Instant
constexpr int kFactorCount = static_cast<int>(sizeof kFactors / sizeof kFactors[0]);
#if PKP_GAME_BUILD == 300
constexpr uint64_t kRateStore = M(0xf8b254);   // in 0xf8b104: str s0, [x19, #0x200] (the text object's letters per frame)
#endif

// The rate in s0 just before the game stores it. The Testing switch gates the row like the tab's other features.
void on_rate_store(::Ctx* c, uint64_t, void*) {
    if (!settings::get_bool(settings::Key::Testing)) return;
    const float f = factor(settings::get_int(settings::Key::TextSpeed));
    if (f == 1.0f) return;
    const float v = c->v[0].f[0];
    if (!(v > 0.0f) || v > 1.0e6f) return;   // held (0), or not a rate (NaN, garbage): left as the game made it
    c->v[0].f[0] = v * f;
}

void install(const FeatureInstall& in) {
#if PKP_GAME_BUILD == 300
    const bool ok = in.hooks.add_inline(in.base + kRateStore, &on_rate_store) != 0;
    NXLOG_I(kTag, "text speed: %s (x%d now; hook main+0x%llx %s)", settings::get_bool(settings::Key::Testing) ? "Testing on" : "Testing off",
            static_cast<int>(factor(settings::get_int(settings::Key::TextSpeed))), static_cast<unsigned long long>(kRateStore),
            ok ? "in" : "refused");
#else
    (void)in;
    (void)&on_rate_store;
    NXLOG_I(kTag, "text speed: only on game 3.0.0, not installed");
#endif
}

}  // namespace

float factor(int pos) { return pos >= 0 && pos < kFactorCount ? kFactors[pos] : 1.0f; }

const Feature kTextSpeedFeature = {.name = "text speed", .install = &install};

}  // namespace nxrt::games::pkp::text_speed
