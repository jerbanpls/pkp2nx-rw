// SPDX-License-Identifier: GPL-3.0-or-later
// Switch port: the mods' entry point, called by the Ounce2NX runtime at the game's start (include/o2n/modhook.h). Checks that the
// game's main is the 3.0.0 build these offsets are for, reads mods.ini, lets each ported feature install its hooks, and adds the
// once-a-frame tick (layout::kFrameStep, as upstream game-layer's registry, core/pkp_game.cpp) that runs the features' game_frame and frame.
// A feature whose file is not built yet is left out (weak symbols), so the list can name every planned feature.
#include <cstring>

#include "core/pkp_feature.h"
#include "core/pkp_layout.h"
#include "core/pkp_settings.h"
#include "nxrt/host.h"
#include "nxrt/log.h"
#include "ui/pkp_options_model.h"

namespace nxrt {
const O2nModHost* g_host;
}

namespace nxrt::games::pkp {
// Every planned feature (weak: absent until its file is ported).
#define PKP_FEATURE(name) extern const Feature name __attribute__((weak));
PKP_FEATURE(kJumpFeature)
PKP_FEATURE(kAimFeature)
namespace key_guide { PKP_FEATURE(kKeyGuideFeature) }
PKP_FEATURE(kSortFeature)
PKP_FEATURE(kSaveNowFeature)
PKP_FEATURE(kItemEditFeature)
PKP_FEATURE(kCraftFeature)
PKP_FEATURE(kBoxTabsFeature)
PKP_FEATURE(kCraftRangeFeature)
PKP_FEATURE(kCheatsFeature)
PKP_FEATURE(kOptionsFeature)
PKP_FEATURE(kLinkInteractFeature)
PKP_FEATURE(kWalkSpeedFeature)   // Faster walking (Testing tab)
PKP_FEATURE(kNetBannerFeature)
PKP_FEATURE(kHttpFeature)
namespace skip_build { PKP_FEATURE(kSkipBuildFeature) }
namespace finish_craft { PKP_FEATURE(kFinishCraftFeature) }
namespace title_continue { PKP_FEATURE(kTitleContinueFeature) }
namespace text_speed { PKP_FEATURE(kTextSpeedFeature) }
namespace day_length { PKP_FEATURE(kDayLengthFeature) }   // Longer days (Testing tab)
PKP_FEATURE(kPauseTraceFeature)   // log only; off: its step hook is now save_now's (2026-12-16)
PKP_FEATURE(kVibTraceFeature)   // rumble check: log only, kept for later; out of the list while rumble is on hold
#undef PKP_FEATURE
}  // namespace nxrt::games::pkp

namespace {

using namespace nxrt::games::pkp;

// Pokopia 3.0.0 main (module id, first 16 bytes).
constexpr uint8_t kMain300[16] = {0x24, 0xb7, 0xf2, 0x79, 0x35, 0x53, 0xd9, 0xd2,
                                  0x74, 0x60, 0x9f, 0xdd, 0x0d, 0xb4, 0xb9, 0x0f};

// The key guide first (sort, save and craft search are its clients), the Settings tab last.
const Feature* const kFeatures[] = {
    &key_guide::kKeyGuideFeature, &kJumpFeature, &kAimFeature, &kSortFeature, &kSaveNowFeature, &kItemEditFeature,
    &kCraftFeature, &kBoxTabsFeature, &kCraftRangeFeature, &kCheatsFeature, &kLinkInteractFeature, &kNetBannerFeature, &kHttpFeature, &skip_build::kSkipBuildFeature, &finish_craft::kFinishCraftFeature, &title_continue::kTitleContinueFeature, &text_speed::kTextSpeedFeature, &kWalkSpeedFeature, &day_length::kDayLengthFeature, &kOptionsFeature,
};
constexpr size_t kCount = sizeof(kFeatures) / sizeof(kFeatures[0]);

HookSet g_sets[kCount];
HookSet g_tick;
nxrt::play::GameFrame g_frame;

int hook_game_frame(::Ctx* c, uint64_t, void*) {
    for (size_t i = 0; i < kCount; ++i)
        if (kFeatures[i] && kFeatures[i]->game_frame) kFeatures[i]->game_frame(c);
    for (size_t i = 0; i < kCount; ++i)
        if (kFeatures[i] && kFeatures[i]->frame) kFeatures[i]->frame(true, 1.0 / 30.0, &g_frame);
    return 0;
}

}  // namespace

extern "C" void o2n_mods_install(const O2nModHost* host) {
    nxrt::g_host = host;
    if (!host->main_build_id || std::memcmp(host->main_build_id, kMain300, sizeof kMain300) != 0) {
        NXLOG_W("mods", "the game's main is not Pokopia 3.0.0: no mods");
        return;
    }
    settings::load(host->game_dir);
    g_tick.add_mid(host->main_base + layout::kFrameStep, &hook_game_frame);
    for (size_t i = 0; i < kCount; ++i) {
        if (!kFeatures[i]) continue;
        const FeatureInstall in{host->main_base, g_sets[i]};
        if (kFeatures[i]->install) kFeatures[i]->install(in);
        NXLOG_I("mods", "%s: %u hook(s)", kFeatures[i]->name, static_cast<unsigned>(g_sets[i].size()));
    }
}

// upstream game-layer's version mapping calls this only for a 2.0.1a build (core/pkp_game_version.h); this port is 3.0.0 only.
namespace nxrt::games::pkp::version_detail {
uint64_t value_has_no_2_0_1a_counterpart(uint64_t v300) { return v300; }
}  // namespace nxrt::games::pkp::version_detail

// At boot, before the log opens (o2n/modhook.h): Testing features on in mods.ini means this run logs at Normal.
extern "C" bool o2n_mods_want_log(const char* game_dir) { return settings::file_bool(game_dir, settings::Key::Testing); }

// The runtime's background thread (o2n/modhook.h), about once a second: settings changed in the game's Settings tab are saved
// to mods.ini here, never on a game thread.
extern "C" void o2n_mods_background(void) {
    nxrt::games::pkp::options_detail::time_sample();   // time travel: the console's time for the Time tab (game threads cannot read it)
    // Testing features on: this run logs at Normal (testers' reports need the log). Once a run; the runtime never lowers it.
    static bool log_forced;
    if (!log_forced && nxrt::g_host && nxrt::g_host->force_log && settings::get_bool(settings::Key::Testing))
        log_forced = nxrt::g_host->force_log("Testing features turned on");
    if (!nxrt::g_host || !settings::dirty()) return;
    NXLOG_I("mods", "settings changed: mods.ini %s", settings::save() ? "saved" : "NOT saved");
}

// The controller's held buttons (libnx HidNpadButton bits: A 0, B 1, X 2, Y 3, L 6, R 7, Plus 10, Minus 11, ...), read by the
// runtime from the game's HID shared memory (o2n/modhook.h). Game threads may call it (save now, craft search).
extern "C" uint64_t pkp_pad_buttons(void) { return nxrt::g_host && nxrt::g_host->pad_buttons ? nxrt::g_host->pad_buttons() : 0; }
