// SPDX-License-Identifier: GPL-3.0-or-later
// Hide the "connection is unstable" banner (Link Play and Cloud Islands). Switch port, written for game 3.0.0 (owner, 2026-12-17).
//
// The network manager rates the session every step and keeps the result at NM + kNetQualityLevel (pkp_layout.h: 0 good, 1 and 2
// "unstable", 3 the warning before the game's own disconnect). One small getter returns that level (main+0x59bbc4 in 3.0.0:
// adrp/ldr NM, ldr w0,[NM,#0xb6624], ret). Its four callers only choose the banner and its text (message ids 0x54/0x55) or a
// signal icon; none decides gameplay. The entry hook answers 0 (good), so the banner never shows.
// The game's own disconnect is a separate timer (kNetQualityTimer) and the pending-send limit; both are untouched, so a really lost
// connection still ends the session, only without the warning before it.
// Always on, no setting: owner asked that Link Play / Cloud Islands behaviour be fixed and not toggleable.
#include <cstdint>
#include <cstring>

#include "core/pkp_feature.h"
#include "core/pkp_game_version.h"
#include "nxrt/log.h"
#include "nxrt/host.h"
#include "nxrt/memory.h"

namespace nxrt::games::pkp {

namespace {

constexpr const char* kTag = "net_banner";
constexpr uint64_t kQualityGetter = M(0x59bbc4);   // returns the u32 quality level
constexpr uint32_t kGetterWord = 0x90018308u;      // adrp x8, ... (first word of the getter in 3.0.0)

int h_level(::Ctx* c, uint64_t, void*) {
    c->x[0] = 0;   // good
    return 1;      // return at once with x0
}

void install(const FeatureInstall& in) {
    const uint64_t a = in.base + kQualityGetter;
    // The game's code is not readable as memory here (round 22/23: read 0); the runtime gives its words (as pkp_hooks.cpp does).
    const uint32_t word = g_host ? g_host->main_word(static_cast<uint32_t>(kQualityGetter)) : 0;
    if (word != kGetterWord) {
        NXLOG_W(kTag, "connection banner not hidden: main+0x%llx holds %08x, expected %08x",
                static_cast<unsigned long long>(kQualityGetter), word, kGetterWord);
        return;
    }
    in.hooks.add_entry(a, &h_level);
    NXLOG_I(kTag, "connection-unstable banner hidden (quality level always good, hook main+0x%llx)",
            static_cast<unsigned long long>(kQualityGetter));
}

}  // namespace

extern const Feature kNetBannerFeature;
const Feature kNetBannerFeature = {.name = "net_banner", .install = &install};

}  // namespace nxrt::games::pkp
