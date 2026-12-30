// SPDX-License-Identifier: GPL-3.0-or-later
// Switch port: the mods' entry point, called by the Ounce2NX runtime at the game's start (include/o2n/modhook.h). Checks that the
// game's main is the 3.0.0 build these offsets are for, reads mods.ini, lets each ported feature install its hooks, and adds the
// once-a-frame tick (layout::kFrameStep, as upstream game-layer's registry, core/pkp_game.cpp) that runs the features' game_frame and frame.
// A feature whose file is not built yet is left out (weak symbols), so the list can name every planned feature.
#include <cstring>

#include "core/pkp_feature.h"
#include "core/pkp_layout.h"
#include "core/pkp_settings.h"
#include "mods/pkp_own_music.h"
#include "nxrt/host.h"
#include "nxrt/log.h"
#include "ui/pkp_achievements.h"
#include "ui/pkp_checklist.h"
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
PKP_FEATURE(kCheatersChestFeature)
PKP_FEATURE(kRescueFeature)
PKP_FEATURE(kDexTeleportFeature)
PKP_FEATURE(kPortalPodFeature)
PKP_FEATURE(kFreeBuildFeature)   // Free Building (Testing tab)
namespace battle { PKP_FEATURE(kBattleFeature) }   // Resident Battle (Testing tab)
PKP_FEATURE(kBigStacksFeature)   // Bigger Stacks (Testing tab); keeps the large stacks of a save, always on
PKP_FEATURE(kCheatsFeature)
PKP_FEATURE(kOptionsFeature)
PKP_FEATURE(kLinkInteractFeature)
PKP_FEATURE(kWalkSpeedFeature)   // Faster walking (Testing tab)
PKP_FEATURE(kFreeCraftFeature)   // Free Crafting (Testing tab)
PKP_FEATURE(kCameraFeature)   // Camera Distance and Building Camera (Testing tab)
PKP_FEATURE(kPhotoCameraFeature)   // Free Photo Camera (Testing tab)
PKP_FEATURE(kNetBannerFeature)
PKP_FEATURE(kHttpFeature)
namespace skip_build { PKP_FEATURE(kSkipBuildFeature) }
namespace finish_craft { PKP_FEATURE(kFinishCraftFeature) }
namespace title_continue { PKP_FEATURE(kTitleContinueFeature) }
namespace text_speed { PKP_FEATURE(kTextSpeedFeature) }
PKP_FEATURE(kAutoRunFeature)
PKP_FEATURE(kPlayAsFeature)   // Play as a Resident (Testing tab)
namespace day_length { PKP_FEATURE(kDayLengthFeature) }   // Longer days (Testing tab)
PKP_FEATURE(kSkipMoviesFeature)   // Skip Movies (Testing tab)
PKP_FEATURE(kHideInfoFeature)   // Hide Screen Info (Testing tab)
PKP_FEATURE(kMinimapFeature)   // Minimap (Testing tab)
PKP_FEATURE(kAchievementsFeature)   // Achievements (Testing tab)
PKP_FEATURE(kChecklistFeature)   // Daily Checklist (Testing tab)
PKP_FEATURE(kMissingFeature)   // What's Missing (Testing tab)
PKP_FEATURE(kGatherFeature)   // Gathering Boost (Testing tab)
PKP_FEATURE(kPowerUpsFeature)   // Longer Food Power-Ups (Testing tab)
namespace undo { PKP_FEATURE(kUndoFeature) }   // Undo Last Block (Testing tab)
namespace legendary { PKP_FEATURE(kLegendaryFeature) }   // Legendary Tracker (Testing tab)
namespace resident_finder { PKP_FEATURE(kResidentFinderFeature) }   // Resident Finder (Testing tab)
PKP_FEATURE(kOwnMusicFeature)   // Your Own Music (Testing tab)
PKP_FEATURE(kItemFinderFeature)   // Item Finder (Testing tab)
PKP_FEATURE(kLookAtFeature)   // Look-At Info (Testing tab)
PKP_FEATURE(kColorsFeature)   // Color Presets and Colorblind Assist (Testing tab)
PKP_FEATURE(kUsbMouseFeature)   // a USB mouse aims where its cursor is, always on
PKP_FEATURE(kGameFixesFeature)   // bugs of game 3.0.0 itself, always on
PKP_FEATURE(kVibTraceFeature)   // rumble check: log only, kept for later; out of the list while rumble is on hold
#undef PKP_FEATURE
}  // namespace nxrt::games::pkp

namespace {

using namespace nxrt::games::pkp;

// Pokopia 3.0.0 main (module id, first 16 bytes).
constexpr uint8_t kMain300[16] = {0x24, 0xb7, 0xf2, 0x79, 0x35, 0x53, 0xd9, 0xd2,
                                  0x74, 0x60, 0x9f, 0xdd, 0x0d, 0xb4, 0xb9, 0x0f};

// The key guide first (sort, save and craft search are its clients), the Settings tab last. The box tabs before the
// sort: both hook the bag's screen, and the box tabs look at the game's own code there first.
const Feature* const kFeatures[] = {
    &key_guide::kKeyGuideFeature, &kJumpFeature, &kAimFeature, &kBoxTabsFeature, &kSortFeature, &kSaveNowFeature,
    &kItemEditFeature, &kCraftFeature, &kCraftRangeFeature, &kCheatersChestFeature, &kRescueFeature, &kCheatsFeature,
    &kLinkInteractFeature, &kNetBannerFeature, &kHttpFeature, &skip_build::kSkipBuildFeature,
    &finish_craft::kFinishCraftFeature, &title_continue::kTitleContinueFeature, &text_speed::kTextSpeedFeature,
    &kWalkSpeedFeature, &day_length::kDayLengthFeature, &kSkipMoviesFeature, &kAutoRunFeature, &kPlayAsFeature,
    &kHideInfoFeature, &kFreeCraftFeature, &kAchievementsFeature, &kCameraFeature, &kDexTeleportFeature,
    &kGatherFeature, &legendary::kLegendaryFeature, &kFreeBuildFeature, &kPowerUpsFeature,
    &resident_finder::kResidentFinderFeature, &kOwnMusicFeature, &kPortalPodFeature, &kMinimapFeature,
    &kPhotoCameraFeature, &kItemFinderFeature, &kLookAtFeature, &undo::kUndoFeature, &battle::kBattleFeature,
    &kChecklistFeature, &kMissingFeature, &kColorsFeature, &kBigStacksFeature, &kUsbMouseFeature, &kGameFixesFeature,
    &kOptionsFeature,
};
constexpr size_t kCount = sizeof(kFeatures) / sizeof(kFeatures[0]);

HookSet g_sets[kCount];
HookSet g_tick;
nxrt::play::GameFrame g_frame;
bool g_vanilla;   // Vanilla Mode, as it was at the start

bool runs(const Feature* f) { return f && (!g_vanilla || f->in_vanilla); }

int hook_game_frame(::Ctx* c, uint64_t, void*) {
    for (size_t i = 0; i < kCount; ++i)
        if (runs(kFeatures[i]) && kFeatures[i]->game_frame) kFeatures[i]->game_frame(c);
    for (size_t i = 0; i < kCount; ++i)
        if (runs(kFeatures[i]) && kFeatures[i]->frame) kFeatures[i]->frame(true, 1.0 / 30.0, &g_frame);
    return 0;
}

}  // namespace

// Pokopia 3.0.0 only: every address in the mods is one of that build.
extern "C" bool o2n_mods_fit(const uint8_t* main_build_id) {
    return main_build_id && std::memcmp(main_build_id, kMain300, sizeof kMain300) == 0;
}

extern "C" void o2n_mods_install(const O2nModHost* host) {
    nxrt::g_host = host;
    if (!o2n_mods_fit(host->main_build_id)) {
        NXLOG_W("mods", "the game's main is not Pokopia 3.0.0: no mods");
        return;
    }
    settings::load(host->game_dir);
    g_vanilla = settings::get_bool(settings::Key::Vanilla);
    if (g_vanilla) NXLOG_I("mods", "Vanilla Mode: repairs only");
    g_tick.add_mid(host->main_base + layout::kFrameStep, &hook_game_frame);
    for (size_t i = 0; i < kCount; ++i) {
        if (!runs(kFeatures[i])) continue;
        const FeatureInstall in{host->main_base, g_sets[i]};
        if (kFeatures[i]->install) kFeatures[i]->install(in);
        NXLOG_I("mods", "%s: %u hook(s)", kFeatures[i]->name, static_cast<unsigned>(g_sets[i].size()));
    }
}

// At boot, before the log opens (o2n/modhook.h): Testing features on in mods.ini means this run logs at Normal.
extern "C" bool o2n_mods_want_log(const char* game_dir) {
    return settings::file_bool(game_dir, settings::Key::Testing) && !settings::file_bool(game_dir, settings::Key::Vanilla);
}

// The runtime's background thread (o2n/modhook.h), about once a second: settings changed in the game's Settings tab are saved
// to mods.ini here, never on a game thread.
extern "C" void o2n_mods_background(void) {
    nxrt::games::pkp::options_detail::time_sample();   // time travel: the console's time for the Time tab (game threads cannot read it)
    nxrt::games::pkp::achievements::background();
    nxrt::games::pkp::own_music::background();
    // Testing features on: this run logs at Normal (testers' reports need the log). Once a run; the runtime never lowers it.
    static bool log_forced;
    if (!log_forced && !g_vanilla && nxrt::g_host && nxrt::g_host->force_log && settings::get_bool(settings::Key::Testing))
        log_forced = nxrt::g_host->force_log("Testing features turned on");
    static unsigned wait;  // calls (seconds) until the next try, after one that failed
    if (wait && --wait) return;
    if (!nxrt::g_host || !settings::dirty()) return;
    const bool saved = settings::save();
    wait = saved ? 0 : 30;
    NXLOG_I("mods", "settings changed: mods.ini %s", saved ? "saved" : "NOT saved (is the SD card full?), next try in 30 s");
}

// The controller's held buttons (libnx HidNpadButton bits: A 0, B 1, X 2, Y 3, L 6, R 7, Plus 10, Minus 11, ...), read by the
// runtime from the game's HID shared memory (o2n/modhook.h). Game threads may call it (save now, craft search).
extern "C" uint64_t pkp_pad_buttons(void) { return nxrt::g_host && nxrt::g_host->pad_buttons ? nxrt::g_host->pad_buttons() : 0; }
