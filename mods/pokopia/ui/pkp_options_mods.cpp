// SPDX-License-Identifier: GPL-3.0-or-later
// Ported to the Switch (Ounce2NX mod hooks) from upstream game-layer's ui/pkp_options_mods.cpp (the Mods tab idea); changes marked "Switch port".
// In-game Options, the Mods tab (pkp_options_model.h): the mod switches and values of core/pkp_settings.h as rows of the game's
// Settings screen. Switch port: this is a new model, not a copy: upstream game-layer's tab edits Modtopia mods; here every row is a settings::Key.
//
// The row source is the table kDefs below: settings rows in Key order (bool: Off / On; whole numbers: a choice of 2..4 values or a
// slider; a switch with one value (Jump momentum, Camera aim): one slider whose first position is Off), then action rows. A row may need a switch (Def::needs). The tab has
// 13 slots; when more rows are shown than fit, the first row is a "Page" slider (Use::Rows) and each page holds 12 rows.
// Values live in vals[] (one per def, all pages); the slots hold the page on screen. Changes reach the settings only when the screen
// commits (settings::set_*; mods.ini is written by the background thread), a discard drops them.
//
// Cheats (src/mods/pkp_cheats.h), a tab of their own (kCheatDefs, the same model class): rows shown while the Cheats row is on. "Add coins" is a slider (pick how many,
// like the Time tab's date rows): its amount is added when the screen commits (leaving Settings), and it starts at None each time.
// Water Gun area is a slider too, set on commit. Refill PP and Bag stacks are action rows (as the screen shows it: switching Cheats shows or hides
// them at once, Use::Rows). An action runs when its row is moved to "Use now" (the game's rows have no A press), on the game thread
// inside the screen's store hook, with that hook's Ctx; the cheats refuse by themselves during Link Play and at the title. The row then
// shows the result ("Done" / "No change") until the screen closes ("functional but confusing").
//
// Testing (kTestingDefs, the same model class): new mods and cheats sit in a tab of their own, behind its own switch
// (Key::Testing), "at least until we prove they are bug free with reports / lack thereof"; they move to Mods or Cheats after that.
// Its cheats (the catalogue rows, Weather, Complete item list) follow the Testing switch, not Cheats, and still refuse in Link Play and at the title.
// Its cheats (the catalogue rows, Weather, Max friendship) follow the Testing switch, not Cheats, and still refuse in Link Play and
// at the title.
// Time of day (PKP1.3-pre2): a slider, Game's own then every hour from 6:00 round to 5:00. On commit it asks the
// Time tab's travel to that hour (time_of_day, pkp_options_time.cpp) and goes back to Game's own, like Add coins: the clock runs on
// from there, the Time tab shows the travel and its Back to real time undoes it.
#include "ui/pkp_options_model.h"

#include <cstring>

#include "core/pkp_settings.h"
#include "mods/pkp_battle.h"
#include "mods/pkp_cheats.h"
#include "mods/pkp_finish_craft.h"
#include "mods/pkp_legendary.h"
#include "mods/pkp_skip_build.h"
#include "mods/pkp_undo.h"
#include "nxrt/log.h"
#include "ui/pkp_resident_finder.h"

namespace nxrt::games::pkp::options_detail {
namespace {

using settings::Key;

// Gated (sliders, not a switch plus a row under it): one slider for a switch and its value: position 0 is Off,
// then the value's positions from `first`. Water: the Water Gun's area as a slider (game's own, 25..100 cells), set on commit.
// TextSpeed: an Int setting shown with names (kTextSpeedNames) instead of numbers.
// List: a slider over a few fixed values (list_of), the first the game's own, set on commit.
enum class Kind : uint8_t { Bool, Int, Percent, Action, Coins, Gated, Water, Weather, TextSpeed, Hour, Speed, List };

struct Def {
    const char* label;
    Kind kind;
    Key key;                      // Key::Count for an action
    Key needs;                    // shown only while this Bool row is on (as the screen shows it); Key::Count: always
    bool (*action)(::Ctx*);       // Kind::Action: true when it changed something
    const char* note;             // an action's description (a setting's is its row's note)
    Kind sub_kind = Kind::Bool;   // Gated: the value's kind (Int or Percent) and key; its first position used
    Key sub = Key::Count;
    int first = 0;
};

constexpr Key kAlways = Key::Count;
// Add coins: slider positions; the last adds up to the game's limit (999,999).
constexpr uint32_t kCoinSteps[] = {0, 100, 500, 1000, 5000, 10000, 50000, 100000, 500000, 999999};
constexpr int kCoinCount = static_cast<int>(sizeof kCoinSteps / sizeof kCoinSteps[0]);
char* put_thousands(char* out, char* end, uint32_t v) {   // 12,345
    char digits[12];
    int n = 0;
    do { digits[n++] = static_cast<char>('0' + v % 10); v /= 10; } while (v && n < 10);
    char* o = out;
    for (int k = n - 1; k >= 0 && o + 1 < end; --k) {
        *o++ = digits[k];
        if (k && k % 3 == 0 && o + 1 < end) *o++ = ',';
    }
    if (o < end) *o = 0;
    return o;
}
bool do_refill_pp(::Ctx* c) { return cheats::refill_pp(c); }
bool do_refill_bag(::Ctx* c) { return cheats::refill_bag(c, 99); }
bool mods_testing_pending();
bool do_complete_items(::Ctx* c) { return cheats::complete_items(c, mods_testing_pending()); }
bool do_learn_moves(::Ctx* c) { return cheats::learn_moves(c, mods_testing_pending()); }
bool do_max_friendship(::Ctx* c) { return cheats::max_friendship(c, mods_testing_pending()); }
// PKP1.3.2: two cheats a row, so the Testing tab keeps two pages (7 rows a page beside the item editor's add rows). Both always run.
bool do_unlock_emotes_styles(::Ctx* c) {
    const bool on = mods_testing_pending();
    const bool a = cheats::unlock_emotes(c, on);
    const bool b = cheats::unlock_photo_styles(c, on);
    return a || b;
}
// The save editor's catalogue, a row per list (a player's request, issue #4).
bool do_learn_recipes(::Ctx* c) { return cheats::unlock_recipes(c, mods_testing_pending()); }
bool do_complete_dex(::Ctx* c) { return cheats::complete_catalogue(c, cheats::Catalogue::Pokedex, mods_testing_pending()); }
bool do_complete_habitats(::Ctx* c) { return cheats::complete_catalogue(c, cheats::Catalogue::Habitats, mods_testing_pending()); }
bool do_complete_cooking(::Ctx* c) { return cheats::complete_catalogue(c, cheats::Catalogue::Cooking, mods_testing_pending()); }
bool do_finish_buildings(::Ctx* c) { return skip_build::finish_all(c); }
bool do_undo(::Ctx* c) { return undo::last_block(c); }
bool do_battle(::Ctx* c) { return battle::start(c); }
bool do_finish_crafting(::Ctx* c) { return finish_craft::finish_all(c); }
constexpr int kWaterStep = 25, kWaterHi = 4;   // 0 (the game's own), 25, 50, 75, 100 cells
constexpr const char* kTextSpeedNames[] = {"Game's own", "Fast", "Faster", "Instant"};   // Key::TextSpeed 0..3 (pkp_text_speed.cpp)
constexpr int kWeatherHi = 4;                 // 0 (the game's own), then weather ids 1..4 (the ids the earlier test bridge documents)
                                              // Lite, 2026-12-20: kWeatherId follows each id; 3 shows rain, 1, 2 and 4 no weather
constexpr int kHourHi = 24, kHourFirst = 6;   // 0 (the game's own), then 24 hours from 6:00 (the developer's list starts in the morning)
int hour_of(int pos) { return (pos - 1 + kHourFirst) % 24; }
constexpr int kSpeedBase = 100, kSpeedStep = 25, kSpeedHi = 4;   // Faster walking, Camera Distance: 100 (the game's own), 125, 150, 175, 200 %
// A slider over a few fixed values: Longer days (the game's own, then 1.5x, 2x, 3x as long), Gathering Boost, and Longer Food Power-Ups.
struct List { int values[4]; const char* names[4]; };
constexpr int kListHi = 3;
constexpr List kDayList = {{100, 150, 200, 300}, {"Game's own", "1.5x", "2x", "3x"}};
constexpr List kTimesList = {{1, 2, 3, 5}, {"Off", "2x", "3x", "5x"}};
const List& list_of(const Def& d) { return d.key == Key::DayLength ? kDayList : kTimesList; }
// A slider over a few fixed values: Longer days (the game's own, then 1.5x, 2x, 3x as long), Gathering Boost and the colors.
struct List { int hi; int values[5]; const char* names[5]; };   // hi: the last position
constexpr List kDayList = {3, {100, 150, 200, 300}, {"Game's own", "1.5x", "2x", "3x"}};
constexpr List kGatherList = {3, {1, 2, 3, 5}, {"Off", "2x", "3x", "5x"}};
constexpr List kPresetList = {4, {0, 1, 2, 3, 4}, {"Game's own", "Vivid", "Warm", "Cool", "Black and White"}};
constexpr List kAssistList = {3, {0, 1, 2, 3}, {"Off", "Red-blind", "Green-blind", "Blue-blind"}};
const List& list_of(const Def& d) {
    switch (d.key) {
        case Key::GatheringBoost: return kGatherList;
        case Key::ColorPreset: return kPresetList;
        case Key::ColorblindAssist: return kAssistList;
        default: return kDayList;
    }
}
const char* list_name(const List& l, int pos) { return l.names[pos < 0 ? 0 : pos > l.hi ? l.hi : pos]; }
int list_value(const List& l, int pos) { return l.values[pos < 0 ? 0 : pos > l.hi ? l.hi : pos]; }
int list_pos(const List& l, double v) {   // the nearest position at or below the value (a hand-written 250 shows as 2x)
    int p = 0;
    for (int k = 1; k <= l.hi; ++k) if (v + 0.5 >= l.values[k]) p = k;
    return p;
}

constexpr Def kDefs[] = {
    {"Jump momentum", Kind::Gated, Key::JumpMomentum, kAlways, nullptr,
     "A running jump keeps running speed in the air. Move left or right: Off, or how much of the speed it keeps.",
     Kind::Percent, Key::JumpMomentumStrength, 1},   // 0 % would be on but do nothing
    {"Camera aim", Kind::Gated, Key::CameraAim, kAlways, nullptr,
     "Abilities and tools aim where the camera looks. Move left or right: Off, the game's own reach, or 1 to 4 extra cells.",
     Kind::Int, Key::CameraAimReach, 0},
    {"Inventory sort", Kind::Bool, Key::InventorySort, kAlways, nullptr, nullptr},
    {"Inventory auto-sort", Kind::Bool, Key::InventoryAutosort, Key::InventorySort, nullptr, nullptr},
    {"Box tabs", Kind::Bool, Key::BoxTabs, kAlways, nullptr, nullptr},
    {"Box tab pages", Kind::Int, Key::BoxTabPages, Key::BoxTabs, nullptr, nullptr},
    {"Big box tabs", Kind::Int, Key::BigBoxTabs, Key::BoxTabs, nullptr, nullptr},
    {"Crafting search", Kind::Bool, Key::CraftSearch, kAlways, nullptr, nullptr},
    {"Save now", Kind::Gated, Key::SaveNow, kAlways, nullptr,
     "A Save prompt in the pause menu that keeps you in the world. Move left or right: Off, asks first, or saves as soon as you press it.",
     Kind::Int, Key::SaveNowAtOnce, 0},
    {"Crafting range", Kind::Bool, Key::CraftRange, kAlways, nullptr, nullptr},
    {"Skip the title", Kind::Bool, Key::TitleSkip, kAlways, nullptr, nullptr},
    // Link Play: interact everywhere is locked on (2026-12-17); no row, so it cannot be turned off.
    // Finish crafting now and Auto-stack: the Testing tab (kTestingDefs). Building time skip: Cheats, out of Testing since PKP1.4.
};
// The Cheats tab (cheats in a menu of their own, not in Mods): the switch, then the cheats it shows.
// Switch port: no Save action here; the pause menu's Y Save (the game's own popup) does it.
constexpr Def kCheatDefs[] = {
    {"Cheats", Kind::Bool, Key::Cheats, kAlways, nullptr, nullptr},
    {"Cheat: Add coins", Kind::Coins, Key::Count, Key::Cheats, nullptr,
     "Cheat. Move left or right to choose how many Life Coins to add. They are added when you leave Settings, up to the game's limit."},
    {"Cheat: Refill PP", Kind::Action, Key::Count, Key::Cheats, &do_refill_pp,
     "Cheat. Move to Use now: refills ability PP to your maximum at once. Shows Done or No change."},
    {"Cheat: Bag stacks to 99", Kind::Action, Key::Count, Key::Cheats, &do_refill_bag,
     "Cheat. Move to Use now: raises every item stack in the bag to 99 at once. Empty slots stay empty. Shows Done or No change."},
    {"Cheat: Water Gun area", Kind::Water, Key::Count, Key::Cheats, nullptr,
     "Cheat. Move left or right to pick the Water Gun's area: the game's own, or 25 to 100 cells. Set when you leave Settings, until a restart."},
    {"Cheat: Building time skip", Kind::Action, Key::Count, Key::Cheats, &do_finish_buildings,
     "Cheat. Use now skips the build time of buildings already started (materials in, Pokemon there). Game 3.0.0; Link Play: host only."},
    {"Item editor", Kind::Bool, Key::ItemEditor, kAlways, nullptr, nullptr},   // its rows: pkp_options_items.cpp (JoinTab)
};
// The Testing tab: the switch, then what it shows; the item editor's add rows follow (JoinTab).
// Building time skip (issue #4), a one-press action, replaced the Y-Y skip (Key::SkipBuild has no row any more); it moved to Cheats in
// PKP1.4 after a player's report that it works.
constexpr Def kTestingDefs[] = {
    {"Testing features", Kind::Bool, Key::Testing, kAlways, nullptr, nullptr},
    {"Finish crafting now", Kind::Action, Key::Count, Key::Testing, &do_finish_crafting,
     "Testing. Use now finishes every item-making job in progress within a moment. Game 3.0.0; Link Play: host only."},
    {"Free Crafting", Kind::Bool, Key::FreeCraft, Key::Testing, nullptr, nullptr},
    {"Gathering Boost", Kind::List, Key::GatheringBoost, Key::Testing, nullptr,
     "Testing cheat. Breaking and picking natural things gives 2, 3, or 5 times as much. Set when you leave Settings. Off in Link Play."},
    {"Free Building", Kind::Bool, Key::FreeBuild, Key::Testing, nullptr, nullptr},
    {"Bigger Stacks", Kind::Bool, Key::BigStacks, Key::Testing, nullptr, nullptr},
    {"Auto-stack", Kind::Bool, Key::AutoStack, Key::Testing, nullptr, nullptr},
    {"Longer Food Power-Ups", Kind::List, Key::LongPowerUps, Key::Testing, nullptr,
     "Testing cheat. A move powered up by a meal stays so for 2, 3, or 5 times as many uses. Set when you leave Settings. Off in Link Play."},
    {"Weather", Kind::Weather, Key::Count, Key::Testing, nullptr,
     "Testing cheat. Pick a weather (3 is rain; 1, 2 and 4 looked clear so far). Set when you leave Settings, held until Game's own."},
    {"Text speed", Kind::TextSpeed, Key::TextSpeed, Key::Testing, nullptr,
     "Testing. Message text appears faster, letter by letter: Fast x2, Faster x4, Instant. Each message still waits for your press."},
    {"Time of day", Kind::Hour, Key::Count, Key::Testing, nullptr,
     "Testing cheat. Moves the clock on to that hour (next day if passed). Close Settings, stay on the pause menu: it saves and reloads. Time tab undoes it."},
    {"Faster walking", Kind::Speed, Key::WalkSpeed, Key::Testing, nullptr,
     "Testing. Walk and run faster on the ground: the game's own, or 125 to 200%. Set when you leave Settings. Off in Link Play."},
    {"Auto-Run", Kind::Bool, Key::AutoRun, Key::Testing, nullptr, nullptr},
    {"Play as a Resident", Kind::Bool, Key::PlayAs, Key::Testing, nullptr, nullptr},
    {"Camera Distance", Kind::Speed, Key::CameraDistance, Key::Testing, nullptr,
     "Testing. The outdoor camera stays farther away: the game's own distance, or 125 to 200%. Set when you leave Settings. Off in Link Play."},
    {"Building Camera", Kind::Bool, Key::BuildingCamera, Key::Testing, nullptr, nullptr},
    {"Free Photo Camera", Kind::Bool, Key::PhotoCamera, Key::Testing, nullptr, nullptr},
    // (PKP1.3-pre2): every real item marked obtained in the item list; none go into the bag (cheats::complete_items).
    {"Complete item list", Kind::Action, Key::Count, Key::Testing, &do_complete_items,
     "Testing cheat. Use now marks every real item as obtained in your item list. Nothing goes into the bag. Shows Done or No change."},
    {"Learn all moves", Kind::Action, Key::Count, Key::Testing, &do_learn_moves,
     "Testing cheat. Use now learns every move ability the game has that you do not know yet. Shows Done or No change. Keep a save backup."},
    {"Max friendship", Kind::Action, Key::Count, Key::Testing, &do_max_friendship,
     "Testing cheat. Use now fills friendship for each Pokemon you have met that is loaded nearby, as the game raises it. Shows Done or No change."},
    // PKP1.3.2 (issue #4): cheats::unlock_emotes + unlock_photo_styles, and a row per list of the catalogue
    // (PKP1.3.2 had them in one row, Complete the catalogue).
    {"Unlock emotes and photo styles", Kind::Action, Key::Count, Key::Testing, &do_unlock_emotes_styles,
     "Testing cheat. Use now learns every emote and unlocks every photo frame and filter. Shows Done or No change. Keep a save backup."},
    {"Learn all recipes", Kind::Action, Key::Count, Key::Testing, &do_learn_recipes,
     "Testing cheat. Use now learns every recipe the game has. Shows Done or No change. Keep a save backup."},
    {"Complete the Pokedex", Kind::Action, Key::Count, Key::Testing, &do_complete_dex,
     "Testing cheat. Use now registers every real Pokedex entry. Shows Done or No change. Keep a save backup."},
    {"Complete the habitats", Kind::Action, Key::Count, Key::Testing, &do_complete_habitats,
     "Testing cheat. Use now registers every real habitat. Shows Done or No change. Keep a save backup."},
    {"Complete the cooking list", Kind::Action, Key::Count, Key::Testing, &do_complete_cooking,
     "Testing cheat. Use now marks every real dish as cooked. Shows Done or No change. Keep a save backup."},
    {"Cheaters Chest", Kind::Bool, Key::CheatersChest, Key::Testing, nullptr, nullptr},
    {"Bigger Portal Pod", Kind::Bool, Key::PortalPod, Key::Testing, nullptr, nullptr},
    {"Go home when stuck", Kind::Bool, Key::GoHome, Key::Testing, nullptr, nullptr},
    {"Skip Movies", Kind::Bool, Key::SkipMovies, Key::Testing, nullptr, nullptr},
    {"Hide Screen Info", Kind::Bool, Key::HideInfo, Key::Testing, nullptr, nullptr},
    {"Minimap", Kind::Bool, Key::Minimap, Key::Testing, nullptr, nullptr},
    {"Look-At Info", Kind::Bool, Key::LookAt, Key::Testing, nullptr, nullptr},
    {"Pokedex Teleport", Kind::Bool, Key::DexTeleport, Key::Testing, nullptr, nullptr},
    {"Resident Finder", Kind::Bool, Key::ResidentFinder, Key::Testing, nullptr, nullptr},   // on: desc() says where it is
    {"Legendary Tracker", Kind::Bool, Key::LegendaryTracker, Key::Testing, nullptr, nullptr},   // on: desc() is what it found
    {"Your Own Music", Kind::Bool, Key::OwnMusic, Key::Testing, nullptr, nullptr},
    {"Item Finder", Kind::Bool, Key::ItemFinder, Key::Testing, nullptr, nullptr},
    {"Resident Battle", Kind::Action, Key::Count, Key::Testing, &do_battle,
     "Testing. Use now starts a friendly match between the two residents nearest to you, within 10 blocks. Close the menus to watch. Off in Link Play."},
    {"Color Presets", Kind::List, Key::ColorPreset, Key::Testing, nullptr,
     "Testing. The world in other colors: Vivid, Warm, Cool, or Black and White. Menus keep theirs. Set when you leave Settings. Off in Link Play."},
    {"Colorblind Assist", Kind::List, Key::ColorblindAssist, Key::Testing, nullptr,
     "Testing. Moves apart colors that look alike to you. Pick the color you see least. Menus stay as they are. Set when you leave Settings. Off in Link Play."},
    {"Achievements", Kind::Bool, Key::Achievements, Key::Testing, nullptr, nullptr},
    {"Undo Last Block", Kind::Action, Key::Count, Key::Testing, &do_undo,
     "Testing. Use now takes back the last block you placed or broke, up to ten. Its item goes to your bag or comes from it."},
    {"Daily Checklist", Kind::Bool, Key::Checklist, Key::Testing, nullptr, nullptr},
    {"What's Missing", Kind::Bool, Key::Missing, Key::Testing, nullptr, nullptr},
    {"Longer days", Kind::List, Key::DayLength, Key::Testing, nullptr,
     "Testing. The in-game clock runs slower; days last 1.5x to 3x (builds too). Off keeps the time reached. Off in Link Play."},
};
constexpr int kModDefs = static_cast<int>(sizeof kDefs / sizeof kDefs[0]);
constexpr int kCheatCount = static_cast<int>(sizeof kCheatDefs / sizeof kCheatDefs[0]);
constexpr int kTestingCount = static_cast<int>(sizeof kTestingDefs / sizeof kTestingDefs[0]);
constexpr int kMax2(int a, int b) { return a > b ? a : b; }
constexpr int kDefCount = kMax2(kMax2(kModDefs, kCheatCount), kTestingCount);   // the most rows one tab has
constexpr int kPerPage = kMaxRows - 1;   // with a Page row
constexpr const char* kUse = "Use now";   // an action's right value; its left one shows its result
enum Result : uint8_t { kNotUsed, kDone, kNoChange };
constexpr const char* kOffOn[2] = {"Off", "On"};

const settings::Row& srow(const Def& d) { return settings::row(d.key); }
int ilo(const Def& d) { return static_cast<int>(srow(d).lo); }
int ihi(const Def& d) { return static_cast<int>(srow(d).hi); }
// Percent: positions 0..4 of 0.25.
constexpr double kPctUnit = 0.25;
int pct_hi(const Def& d) { return static_cast<int>((srow(d).hi - srow(d).lo) / kPctUnit + 0.5); }

int position_of(const Def& d, double v) {
    switch (d.kind) {
        case Kind::Bool: return v != 0.0 ? 1 : 0;
        case Kind::Int:
        case Kind::TextSpeed: { const int p = static_cast<int>(v + (v < 0 ? -0.5 : 0.5)) - ilo(d); return p < 0 ? 0 : p > ihi(d) - ilo(d) ? ihi(d) - ilo(d) : p; }
        case Kind::Percent: { const int p = static_cast<int>((v - srow(d).lo) / kPctUnit + 0.5); return p < 0 ? 0 : p > pct_hi(d) ? pct_hi(d) : p; }
        case Kind::Speed: { const int p = static_cast<int>((v - kSpeedBase) / kSpeedStep + 0.5); return p < 0 ? 0 : p > kSpeedHi ? kSpeedHi : p; }
        case Kind::List: return list_pos(list_of(d), v);
        case Kind::Action:
        case Kind::Coins:
        case Kind::Gated:
        case Kind::Water:
        case Kind::Weather:
        case Kind::Hour: break;
    }
    return 0;
}
// A Gated row's value as a row of its own.
constexpr Def sub_of(const Def& d) { return Def{d.label, d.sub_kind, d.sub, kAlways, nullptr, nullptr}; }
int sub_hi(const Def& d) { const Def s = sub_of(d); return s.kind == Kind::Percent ? pct_hi(s) : ihi(s) - ilo(s); }
int gated_pos(const Def& d, bool on, double v) {   // 0 Off, else 1 + the value's position from `first`
    if (!on) return 0;
    const int p = position_of(sub_of(d), v) - d.first;
    return 1 + (p < 0 ? 0 : p);
}

class ModsTab final : public TabModel {
public:
    // free_page: one page more, for the rows of another model (JoinTab).
    constexpr ModsTab(const Def* defs, int count, bool free_page = false) : defs_(defs), nd_(count), free_page_(free_page) {}

    bool last_page() const { return page_ == pages_ - 1; }

    int count() const override { return n_; }
    Shape shape(int i) const override {
        if (slot_def_[i] < 0) return Shape{0, 0, pages_ - 1, Use::Rows};
        const Def& d = defs_[slot_def_[i]];
        switch (d.kind) {
            case Kind::Bool: return Shape{2, 0, 1, has_dependents(d.key) ? Use::Rows : Use::Value};
            case Kind::Int:
            case Kind::TextSpeed: {
                const int n = ihi(d) - ilo(d) + 1;
                return n <= 4 ? Shape{static_cast<uint8_t>(n), 0, n - 1, Use::Value} : Shape{0, 0, n - 1 > 255 ? 255 : n - 1, Use::Value};
            }
            case Kind::Percent: return Shape{0, 0, pct_hi(d), Use::Value};
            case Kind::Action: return Shape{2, 0, 1, Use::Press};
            case Kind::Coins: return Shape{0, 0, kCoinCount - 1, Use::Value};
            case Kind::Gated: return Shape{0, 0, 1 + sub_hi(d) - d.first, Use::Value};
            case Kind::Water: return Shape{0, 0, kWaterHi, Use::Value};
            case Kind::Weather: return Shape{0, 0, kWeatherHi, Use::Value};
            case Kind::Hour: return Shape{0, 0, kHourHi, Use::Value};
            case Kind::Speed: return Shape{0, 0, kSpeedHi, Use::Value};
            case Kind::List: return Shape{0, 0, list_of(d).hi, Use::Value};
        }
        return Shape{};
    }
    const char* label(int i) const override { return slot_def_[i] < 0 ? "Page" : defs_[slot_def_[i]].label; }
    const char* desc(int i) const override {
        if (slot_def_[i] < 0) return "Move left or right to see the other page. Changes on every page are kept and apply when you leave Settings.";
        const Def& d = defs_[slot_def_[i]];
        if (d.key == Key::LegendaryTracker && cur[i])
            if (const char* now = legendary::status()) return now;
        if (d.key == Key::ResidentFinder && cur[i])
            if (const char* now = resident_finder::status()) return now;
        return d.note ? d.note : srow(d).note;
    }
    const char* value_text(int i, int pos, char* out, size_t n) const override {
        if (slot_def_[i] < 0) {
            char* e = put_str(out, out + n, "Page ");
            e = put_int(e, static_cast<size_t>(out + n - e), pos + 1);
            e = put_str(e, out + n, " of ");
            put_int(e, static_cast<size_t>(out + n - e), pages_);
            return out;
        }
        const Def& d = defs_[slot_def_[i]];
        switch (d.kind) {
            case Kind::Bool: return kOffOn[pos ? 1 : 0];
            case Kind::Int: put_int(out, n, ilo(d) + pos); return out;
            case Kind::TextSpeed: {
                const int p = ilo(d) + pos;
                return p >= 0 && p < static_cast<int>(sizeof kTextSpeedNames / sizeof kTextSpeedNames[0]) ? kTextSpeedNames[p] : "Game's own";
            }
            case Kind::Percent: { char* e = put_int(out, n, pos * 25); put_str(e, out + n, "%"); return out; }
            case Kind::Action:
                if (pos) return kUse;
                if (result_[slot_def_[i]] == kNotUsed) return "Not used";
                // Building time skip says why (a "No change" report on a Gray Hut, issue #4).
                if (d.action == &do_finish_buildings) return skip_build::result_text();
                if (d.action == &do_undo) return undo::result_text();
                return result_[slot_def_[i]] == kDone ? "Done" : "No change";
            case Kind::Gated: {
                if (pos <= 0) return "Off";
                const Def s = sub_of(d);
                const int sp = pos - 1 + d.first;
                if (s.kind == Kind::Percent) { char* e = put_int(out, n, sp * 25); put_str(e, out + n, "%"); return out; }
                const int v = ilo(s) + sp;
                if (s.key == Key::SaveNowAtOnce) return v ? "Saves at once" : "Asks first";
                if (!v) return "Game's own reach";
                char* e = put_str(out, out + n, "+");
                e = put_int(e, static_cast<size_t>(out + n - e), v);
                put_str(e, out + n, v == 1 ? " cell" : " cells");
                return out;
            }
            case Kind::Water: {
                if (pos <= 0) return "Game's own";
                char* e = put_int(out, n, pos * kWaterStep);
                put_str(e, out + n, " cells");
                return out;
            }
            case Kind::Weather: {   // developer's Lite test, 2026-12-20: 3 is rain; 1, 2 and 4 showed no weather (clear skies)
                if (pos <= 0) return "Game's own";
                char* e = put_str(out, out + n, pos == 3 ? "Rain (" : "Clear (");
                e = put_int(e, static_cast<size_t>(out + n - e), pos);
                put_str(e, out + n, ")");
                return out;
            }
            case Kind::Hour: {   // "6:00"
                if (pos <= 0 || pos > kHourHi) return "Game's own";
                char* e = put_int(out, n, hour_of(pos));
                put_str(e, out + n, ":00");
                return out;
            }
            case Kind::Speed: {
                if (pos <= 0) return "Game's own";
                char* e = put_int(out, n, kSpeedBase + (pos > kSpeedHi ? kSpeedHi : pos) * kSpeedStep);
                put_str(e, out + n, "%");
                return out;
            }
            case Kind::List: return list_name(list_of(d), pos);
            case Kind::Coins: {
                const int p = pos < 0 ? 0 : pos >= kCoinCount ? kCoinCount - 1 : pos;
                if (p == 0) return "None";
                if (p == kCoinCount - 1) return "Up to the limit";
                out[0] = '+';
                put_thousands(out + 1, out + n, kCoinSteps[p]);
                return out;
            }
        }
        return "";
    }
    int def(int i) const override {
        if (slot_def_[i] < 0) return 0;
        const Def& d = defs_[slot_def_[i]];
        if (d.kind == Kind::Gated) return gated_pos(d, srow(d).def != 0.0, settings::row(d.sub).def);
        return d.kind == Kind::Action || d.kind == Kind::Coins || d.kind == Kind::Water || d.kind == Kind::Weather || d.kind == Kind::Hour ? 0 : position_of(d, srow(d).def);
    }

    void open(::Ctx*) override {
        for (int d = 0; d < nd_; ++d) { vals_[d] = orig_v_[d] = current(d); result_[d] = kNotUsed; }
        page_ = 0;
        layout();
    }
    void commit(::Ctx* c) override {
        store();
        for (int d = 0; d < nd_; ++d) {
            // A weather still held while its switch (Testing) goes off is given back to the game (the release is a guess: pkp_cheats.cpp).
            if (defs_[d].kind == Kind::Weather && !shown_now(d) && cheats::weather_choice()) {
                cheats::set_weather(c, 0, true);
                vals_[d] = 0;
                continue;
            }
            if (defs_[d].kind == Kind::Action || vals_[d] == orig_v_[d]) continue;
            if (defs_[d].kind == Kind::Coins) {   // only while Cheats is on as the screen shows it
                const int p = vals_[d] < 0 ? 0 : vals_[d] >= kCoinCount ? kCoinCount - 1 : vals_[d];
                if (shown_now(d)) cheats::add_coins(c, kCoinSteps[p]);
                vals_[d] = 0;   // added once: the slider (and its slot, if on screen) goes back to None
                for (int i = 0; i < n_; ++i)
                    if (slot_def_[i] == d) cur[i] = 0;
                continue;
            }
            if (defs_[d].kind == Kind::Water) {   // only while Cheats is on as the screen shows it
                if (shown_now(d)) cheats::set_water_area(vals_[d] * kWaterStep);
                continue;
            }
            if (defs_[d].kind == Kind::Weather) {   // only while its switch (Testing) is on as the screen shows it
                if (shown_now(d)) cheats::set_weather(c, vals_[d], true);
                continue;
            }
            if (defs_[d].kind == Kind::Hour) {   // only while Testing is on as the screen shows it; asked once, then Game's own again
                if (shown_now(d) && vals_[d] > 0 && vals_[d] <= kHourHi) time_of_day(c, hour_of(vals_[d]));
                vals_[d] = 0;
                for (int i = 0; i < n_; ++i)
                    if (slot_def_[i] == d) cur[i] = 0;
                continue;
            }
            apply(defs_[d], vals_[d]);
            if (defs_[d].key != Key::Count)
                NXLOG_I("options", "set: \"%s\" position %d -> %d, setting now %d", defs_[d].label, orig_v_[d], vals_[d],
                        settings::get_int(defs_[d].key));
        }
    }
    void accept() override {
        for (int d = 0; d < nd_; ++d) orig_v_[d] = vals_[d];
        for (int i = 0; i < kSlots; ++i) orig[i] = cur[i];
    }
    void revert() override {
        for (int d = 0; d < nd_; ++d) vals_[d] = orig_v_[d];
        layout();   // a switch put back may hide or show rows
    }
    void store() override {   // the slots' values into vals_
        for (int i = 0; i < n_; ++i)
            if (slot_def_[i] >= 0) vals_[slot_def_[i]] = cur[i];
    }
    void press(::Ctx* c, int i, int) override {
        cur[i] = orig[i] = 0;
        const int d = slot_def_[i];
        if (d >= 0 && defs_[d].action) result_[d] = defs_[d].action(c) ? kDone : kNoChange;
    }
    // The Page row, or a switch other rows depend on (Cheats, Box tabs), moved; the screen has stored the slots (store() ran).
    void pick(int i, int pos) override {
        if (slot_def_[i] >= 0) {
            vals_[slot_def_[i]] = pos ? 1 : 0;
            keep_def_ = slot_def_[i];   // the switch stays on the page on screen, so the cursor can stay on it
            layout();
            return;
        }
        page_ = pos < 0 ? 0 : pos >= pages_ ? pages_ - 1 : pos;
        layout();
    }
    bool hidden_changes() const override {   // rows not on the page on screen
        for (int d = 0; d < nd_; ++d) {
            bool on_screen = false;
            for (int i = 0; i < n_; ++i) on_screen = on_screen || slot_def_[i] == d;
            if (!on_screen && defs_[d].kind != Kind::Action && vals_[d] != orig_v_[d]) return true;
        }
        return false;
    }
    bool changed() const override {
        for (int d = 0; d < nd_; ++d)
            if (defs_[d].kind != Kind::Action && vals_[d] != orig_v_[d]) return true;
        return false;
    }
    // Switch port: a switch as the screen shows it (the slots on screen first, then vals_), so another tab can follow it before commit.
    bool pending_bool(settings::Key key) const {
        for (int d = 0; d < nd_; ++d) {
            if (defs_[d].kind != Kind::Bool || defs_[d].key != key) continue;
            for (int i = 0; i < n_; ++i)
                if (slot_def_[i] == d) return cur[i] != 0;
            return vals_[d] != 0;
        }
        return settings::get_bool(key);
    }

private:
    bool has_dependents(Key k) const {
        if (k == Key::ItemEditor || k == Key::Testing) return true;   // the item editor's rows follow them (JoinTab, pkp_options_items.cpp)
        for (int d = 0; d < nd_; ++d)
            if (defs_[d].needs == k) return true;
        return false;
    }
    bool shown_now(int d) const {
        const Key k = defs_[d].needs;
        if (k == kAlways) return true;
        for (int e = 0; e < nd_; ++e)
            if (defs_[e].kind == Kind::Bool && defs_[e].key == k) return vals_[e] != 0;
        return settings::get_bool(k);
    }
    int current(int d) const {
        const Def& def = defs_[d];
        if (def.kind == Kind::Gated) return gated_pos(def, settings::get_bool(def.key), settings::get_double(def.sub));
        if (def.kind == Kind::Water) {
            const int p = cheats::water_area() / kWaterStep;
            return p < 0 ? 0 : p > kWaterHi ? kWaterHi : p;
        }
        if (def.kind == Kind::Weather) {
            const int p = cheats::weather_choice();
            return p < 0 ? 0 : p > kWeatherHi ? kWeatherHi : p;
        }
        return def.kind == Kind::Action || def.kind == Kind::Coins || def.kind == Kind::Hour ? 0 : position_of(def, settings::get_double(def.key));
    }
    static void apply(const Def& d, int pos) {
        switch (d.kind) {
            case Kind::Bool: settings::set_bool(d.key, pos != 0); break;
            case Kind::Int:
            case Kind::TextSpeed: settings::set_int(d.key, ilo(d) + pos); break;
            case Kind::Percent: settings::set_double(d.key, srow(d).lo + pos * kPctUnit); break;
            case Kind::Speed: settings::set_int(d.key, kSpeedBase + (pos < 0 ? 0 : pos > kSpeedHi ? kSpeedHi : pos) * kSpeedStep); break;
            case Kind::List: settings::set_int(d.key, list_value(list_of(d), pos)); break;
            case Kind::Gated:
                settings::set_bool(d.key, pos != 0);
                if (pos) apply(sub_of(d), pos - 1 + d.first);   // Off keeps the value for the next time it is turned on
                break;
            case Kind::Action:
            case Kind::Coins:
            case Kind::Water:
            case Kind::Weather:
            case Kind::Hour: break;
        }
    }
    // The rows shown now, in def order, split into pages; the slots of the current page, loaded from vals_.
    void layout() {
        int vis[kDefCount], nv = 0;
        for (int d = 0; d < nd_; ++d)
            if (shown_now(d)) vis[nv++] = d;
        const int per = kMaxRows - 1;   // rows per page, with the Page row
        const bool paged = nv > kMaxRows;
        pages_ = paged ? (nv + per - 1) / per + free_page_ : 1;
        if (keep_def_ >= 0) {   // a switch was moved: the page that holds it (rows above it may have come or gone)
            for (int k = 0; k < nv; ++k)
                if (vis[k] == keep_def_) { page_ = paged ? k / per : 0; break; }
            keep_def_ = -1;
        }
        if (page_ >= pages_) page_ = pages_ - 1;
        n_ = 0;
        if (paged) slot_def_[n_++] = -1;
        const int first = paged ? page_ * per : 0, last = paged ? first + per : nv;
        for (int k = first; k < last && k < nv; ++k) slot_def_[n_++] = vis[k];
        for (int i = n_; i < kSlots; ++i) slot_def_[i] = -2;
        load();
    }
    void load() {
        for (int i = 0; i < kSlots; ++i) {
            if (i >= n_) { cur[i] = orig[i] = 0; continue; }
            if (slot_def_[i] < 0) { cur[i] = orig[i] = page_; continue; }
            cur[i] = vals_[slot_def_[i]];
            orig[i] = orig_v_[slot_def_[i]];
        }
    }

    int vals_[kDefCount] = {}, orig_v_[kDefCount] = {};
    uint8_t result_[kDefCount] = {};   // an action's last result while the screen is open
    int slot_def_[kSlots] = {-2, -2, -2, -2, -2, -2, -2, -2, -2, -2, -2, -2, -2, -2};   // def of a slot; -1 the Page row
    int n_ = 0, pages_ = 1, page_ = 0;
    int keep_def_ = -1;
    const Def* defs_;
    int nd_;                // def of the switch just moved (layout() keeps its page)
    bool free_page_ = false;
};

constinit ModsTab g_mods(kDefs, kModDefs);
constinit ModsTab g_cheats(kCheatDefs, kCheatCount);
constinit ModsTab g_testing(kTestingDefs, kTestingCount, true);   // the last page: the item editor's add rows (Item list, Item to add, Add count)

bool mods_testing_pending() { return g_testing.pending_bool(settings::Key::Testing); }

}  // namespace

TabModel& mods_tab() { return g_mods; }
TabModel& cheat_rows_tab() { return g_cheats; }
TabModel& testing_rows_tab() { return g_testing; }
bool testing_rows_last_page() { return g_testing.last_page(); }

bool mods_item_editor_on() { return g_cheats.pending_bool(settings::Key::ItemEditor); }
bool mods_testing_on() { return mods_testing_pending(); }

}  // namespace nxrt::games::pkp::options_detail
