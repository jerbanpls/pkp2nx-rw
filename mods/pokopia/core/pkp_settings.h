// SPDX-License-Identifier: GPL-3.0-or-later
// Switch port of upstream game-layer's [pkp] settings (core/pkp_settings.h), reduced to the ported mods. Values come from mods.ini in the
// game's folder (name = value a line), read once at the game's start (pkp_mods.cpp); the in-game Settings tab sets them live and
// saves them. Names, defaults and ranges: upstream game-layer's core/pkp_settings_table.h, plus the Switch-only rows at the end.
#pragma once
#include <cstddef>
#include <cstdint>

namespace nxrt::games::pkp::settings {

enum class Key : uint8_t {
    JumpMomentum,
    JumpMomentumStrength,
    CameraAim,
    CameraAimReach,
    InventorySort,
    InventoryAutosort,
    AutoStack,
    BoxTabs,
    BoxTabPages,
    BigBoxTabs,
    CraftSearch,
    ItemEditor,
    SaveNow,
    // Switch-only rows (Modtopia mods ported here)
    CraftRange,          // unlimited crafting storage range (cycalo)
    Cheats,              // simple cheats (Doker): the actions are rows of the Settings tab
    SkipBuild,           // retired 2026-12-20 (the Y-Y skip); no row, read by nothing; kept so old mods.ini files read
    TimeZone,            // the Time tab's time zone, hours from UTC (issue #1); not a Mods tab row
    Testing,             // the Testing tab's switch: new mods and cheats live there until reports show them bug free
    TextSpeed,           // Testing tab: message text letter reveal, 0 the game's own, 1 Fast, 2 Faster, 3 Instant
    WalkSpeed,           // Faster walking (Testing tab): the player's ground speed in percent, 100 = the game's own
    DayLength,           // Longer days (Testing tab): the in-game day's length in percent of a normal one, 100 = the game's own
    TitleSkip,           // the first title screen after the start continues the save with no press
    SaveNowAtOnce,       // the Save prompt saves with no question first
    CheatersChest,       // Testing tab: a storage box from the shop with the same items in every town
    GoHome,              // Testing tab: L + R + ZL + ZR held goes home, for a player who is stuck
    SkipMovies,          // Testing tab: the game's movies end about a second after they are called for
    AutoRun,             // Testing tab: a press of the left stick keeps the player going forward
    HideInfo,            // Testing tab: the left stick held in hides the world's on-screen info
    FreeCraft,           // Free Crafting (Testing tab): the crafting screen needs and takes no materials
    Achievements,        // Testing tab: goals counted from the save, with a tab of their own (that tab: from the next start)
    Checklist,           // Testing tab: today's things to do, on a tab of their own (that tab: from the next start)
    Missing,             // Testing tab: what the save still lacks, by name, on a tab of its own (that tab: from the next start)
    CameraDistance,      // Camera Distance (Testing tab): the outdoor camera's distance in percent, 100 = the game's own
    BuildingCamera,      // Testing tab: the camera higher and farther away while a block or furniture is in hand
    DexTeleport,         // Testing tab: Minus on a Pokedex entry goes to that resident
    GatheringBoost,      // Gathering Boost (Testing tab): natural things give this many times as much, 1 = the game's own
    LegendaryTracker,    // Testing tab: the row says whether a legendary can appear on the next Dream Island trip
    ResidentFinder,      // Testing tab: the resident of the last Pokedex entry gets a large picture on the pause menu's map
    FreeBuild,           // Testing tab: a building order needs no materials and one helper
    LongPowerUps,        // Longer Food Power-Ups (Testing tab): a meal's power-up lasts this many times as many uses, 1 = the game's own
    OwnMusic,            // Testing tab: the player's own WAV files in place of a town's music
    PortalPod,           // Testing tab: the Portal Pod has 140 slots
    Minimap,             // Testing tab: the pause menu's town map is shown in the world too
    PhotoCamera,         // Testing tab: L + R in photo mode lets the camera go
    ItemFinder,          // Testing tab: which boxes of this town hold an item, on a tab of its own (that tab: from the next start)
    LookAt,              // Testing tab: the name of what is in the middle of the picture
    PlayAs,              // Testing tab: the player looks like the resident that stood nearest
    ColorPreset,         // Color Presets (Testing tab): 0 the game's own, 1 Vivid, 2 Warm, 3 Cool, 4 Black and White
    ColorblindAssist,    // Testing tab: 0 off, or the cone that is missing: 1 red, 2 green, 3 blue
    BigStacks,           // Testing tab: a slot holds up to 255 of an item
    HideModTabs,         // no Mods, Cheats and Testing tabs in the game's Settings; set outside the game (no row), read at the start
    Vanilla,             // Vanilla Mode: only features marked in_vanilla are installed; set outside the game (no row), read at the start
    Count,
};

struct Row {
    const char* name;
    bool is_bool;
    double def, lo, hi;
    bool opt_in;          // off by default, the player opts in
    const char* note;     // one line, for the Settings tab
};

const Row& row(Key k);
bool get_bool(Key k);
double get_double(Key k);
int get_int(Key k);
void set_bool(Key k, bool v);
void set_double(Key k, double v);
void set_int(Key k, int v);
// The values changed since the last save (the Settings tab saves on a thread that may use files).
bool dirty();

// Boot only (newlib): reads <game_dir>/mods.ini; save() writes it (not on a game thread).
void load(const char* game_dir);
bool save();
// One on/off setting straight from <game_dir>/mods.ini, as load() would read it (its default when the file or line is missing).
// Changes nothing and logs nothing: for the runtime's boot, before the mods are installed (newlib, launcher thread).
bool file_bool(const char* game_dir, Key k);

}  // namespace nxrt::games::pkp::settings
