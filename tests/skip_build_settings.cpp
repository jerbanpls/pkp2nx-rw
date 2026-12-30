// Exercise the real Mods tab and mods.ini with a new empty test directory. Since 2026-12-20 (issue #4) the Y-Y skip is retired and
// Cheats has a "Building time skip" action row (skip_build::finish_all, a stand-in here).
// Build with -std=c++20 -Iinclude -Imods/pokopia and the three sources
// mods/pokopia/{pkp_settings.cpp,ui/pkp_options_mods.cpp,ui/pkp_options_items.cpp}.
#include "core/pkp_settings.h"
#include "mods/pkp_cheats.h"
#include "mods/pkp_legendary.h"
#include "ui/pkp_resident_finder.h"
#include "mods/pkp_day_length.h"
#include "mods/pkp_finish_craft.h"
#include "mods/pkp_skip_build.h"
#include "mods/pkp_undo.h"
#include "nxrt/host.h"
#include "ui/pkp_item_edit.h"
#include "ui/pkp_options_model.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

namespace nxrt {
const O2nModHost* g_host = nullptr;
}
namespace nxrt::games::pkp::legendary {
const char* g_status = nullptr;
const char* status() { return g_status; }
}

namespace nxrt::games::pkp::resident_finder {
const char* status() { return legendary::g_status; }
}

namespace nxrt::games::pkp::cheats {
uint32_t g_coins_added = 0;
int g_coin_calls = 0;
bool add_coins(Ctx*, uint32_t n) { g_coins_added += n; ++g_coin_calls; return n != 0; }
bool refill_pp(Ctx*) { return false; }
bool refill_bag(Ctx*, int) { return false; }
int g_recipe_calls = 0, g_weather = 0, g_weather_sets = 0;
bool g_last_on = false;
bool unlock_recipes(Ctx*, bool on) { g_last_on = on; ++g_recipe_calls; return g_recipe_calls > 1; }
int g_items_calls = 0;
bool complete_items(Ctx*, bool on) { g_last_on = on; ++g_items_calls; return g_items_calls > 1; }
int g_move_calls = 0;
bool learn_moves(Ctx*, bool on) { g_last_on = on; ++g_move_calls; return g_move_calls > 1; }
bool set_weather(Ctx*, int id, bool on) { g_last_on = on; g_weather = id; ++g_weather_sets; return true; }
int weather_choice() { return g_weather; }
int g_friend_calls = 0;
bool max_friendship(Ctx*, bool on) { g_last_on = on; ++g_friend_calls; return g_friend_calls > 1; }
int g_emote_calls = 0, g_style_calls = 0;
bool unlock_emotes(Ctx*, bool on) { g_last_on = on; ++g_emote_calls; return g_emote_calls > 1; }
bool unlock_photo_styles(Ctx*, bool on) { g_last_on = on; ++g_style_calls; return g_style_calls > 1; }
int g_list_calls[3] = {};
bool complete_catalogue(Ctx*, Catalogue list, bool on) { g_last_on = on; return ++g_list_calls[static_cast<int>(list)] > 1; }
int g_water = 0, g_water_sets = 0;
int water_area() { return g_water; }
void set_water_area(int a) { g_water = a; ++g_water_sets; }
}
namespace nxrt::games::pkp::skip_build {
bool g_finish_result = false;
int g_finish_calls = 0;
const char* g_finish_text = "No change";
bool finish_all(Ctx*) { ++g_finish_calls; return g_finish_result; }
const char* result_text() { return g_finish_text; }
}

namespace nxrt::games::pkp::undo {
bool last_block(Ctx*) { return true; }
const char* result_text() { return "Undone"; }
}
namespace nxrt::games::pkp::battle { bool start(Ctx*) { return false; } }

// The Time tab's travel to an hour (pkp_options_time.cpp), as the Testing tab's "Time of day" calls it.
namespace nxrt::games::pkp::options_detail {
int g_hour = -1, g_hour_calls = 0;
bool time_of_day(Ctx*, int hour) { g_hour = hour; ++g_hour_calls; return true; }
}

namespace nxrt::games::pkp::finish_craft {
bool g_craft_result = false;
int g_craft_calls = 0;
bool finish_all(Ctx*) { ++g_craft_calls; return g_craft_result; }
}

// Stand-ins for the game-reading item editor, to run the real Items tab (ui/pkp_options_items.cpp) on the host.
namespace nxrt::games::pkp::item_edit {
uint32_t g_added_id = 0, g_added_count = 0, g_set_count = 0;
void read_bag(Ctx*, Bag* b, bool on) {
    b->n = 0;
    b->max_stack = on ? 99 : 0;
    b->why = on ? "" : "Turn on Item editor in the Cheats tab first.";
    if (!on) return;
    b->n = 2;
    b->stacks[0] = {3, 11, 5, "apple"};
    b->stacks[1] = {7, 12, 40, "<b>log</b>"};
}
bool set_count(Ctx*, const Stack&, uint32_t n) { g_set_count = n; return true; }
void name_of(Ctx*, uint32_t id, char* out, size_t len) { std::snprintf(out, len, id == 150 ? "<i>wood</i> chair" : id == 151 ? "" : "thing"); }
bool is_recipe(Ctx*, uint32_t id) { return id == 152; }
bool g_add_on = false;
uint32_t add_item(Ctx*, uint32_t id, uint32_t n, bool on) { g_added_id = id; g_added_count = n; g_add_on = on; return n; }
// The game's items in the stand-in: ids 1..250 have a record and a name, except 151 (no name); the rest have none.
int g_list_calls = 0;
uint32_t list_addable(Ctx*, uint16_t* out, uint32_t max) {
    ++g_list_calls;
    uint32_t n = 0;
    for (uint32_t id = 1; id <= 250 && n < max; ++id)
        if (id != 151) out[n++] = static_cast<uint16_t>(id);
    return n;
}
}

// A stand-in for the item editor's two rows (the real one reads the game's bag).
struct FakeBag final : nxrt::games::pkp::options_detail::TabModel {
    int committed = -1;
    int count() const override { return 2; }
    nxrt::games::pkp::options_detail::Shape shape(int) const override { return {0, 0, 20, nxrt::games::pkp::options_detail::Use::Value}; }
    const char* label(int i) const override { return i == 0 ? "Item" : "New count"; }
    const char* desc(int) const override { return "bag"; }
    const char* value_text(int, int, char*, size_t) const override { return "x"; }
    int def(int) const override { return 0; }
    void open(Ctx*) override { for (int i = 0; i < nxrt::games::pkp::options_detail::kSlots; ++i) cur[i] = orig[i] = 0; }
    void commit(Ctx*) override { committed = cur[1]; cur[1] = 0; }
} g_bag;
bool g_bag_on = false;
nxrt::games::pkp::options_detail::TabModel& fake_bag() { return g_bag; }
bool fake_bag_on() { return g_bag_on; }

int main(int argc, char** argv) {
    using namespace nxrt::games::pkp;
    using settings::Key;
    if (argc != 2 || !std::filesystem::create_directory(argv[1])) return 2;
    // Every mod and cheat is off for a new player, also at the next start, when there is a log of the first one.
    // Who played before keeps the four that were on, and an own choice in the file always stands.
    {
        namespace fs = std::filesystem;
        constexpr Key kFour[] = {Key::JumpMomentum, Key::CameraAim, Key::InventorySort, Key::SaveNow};
        const auto start = [&](const char* name, const char* left, const char* ini) {
            const fs::path d = fs::path(argv[1]).concat(name);
            fs::create_directories(d / "logs");
            if (left) std::ofstream(d / left) << "x";
            if (ini) std::ofstream(d / "mods.ini") << ini;
            settings::load(d.c_str());
            return d;
        };
        const fs::path fresh = start("-new", nullptr, nullptr);
        for (size_t i = 0; i < static_cast<size_t>(Key::Count); ++i)
            if (settings::row(static_cast<Key>(i)).is_bool) assert(!settings::get_bool(static_cast<Key>(i)));
        assert(fs::exists(fresh / "mods.ini") && !settings::dirty());
        std::ofstream(fresh / "logs/prev.log") << "x";
        std::ofstream(fresh / "start-reads.bin") << "x";
        settings::load(fresh.c_str());
        for (Key k : kFour) assert(!settings::get_bool(k));
        fs::create_directories(fs::path(argv[1]).concat("-failed") / "logs");   // only ever a start that failed
        std::ofstream(fs::path(argv[1]).concat("-failed") / "logs/last-summary.txt") << "Boot failed: no game files";
        start("-failed", nullptr, nullptr);
        for (Key k : kFour) assert(!settings::get_bool(k));
        start("-app", nullptr, "hide_mod_tabs = on\n");   // new, and only the PC app wrote the file
        for (Key k : kFour) assert(!settings::get_bool(k));
        assert(settings::get_bool(Key::HideModTabs));
        for (const char* left : {"logs/prev.log", "start-reads.bin", "logs/last-summary.txt"}) {
            const fs::path old = start((std::string("-old") + fs::path(left).filename().string()).c_str(), left, nullptr);
            for (Key k : kFour) assert(settings::get_bool(k));
            assert(!settings::get_bool(Key::Cheats) && !settings::get_bool(Key::Testing));
            fs::remove(old / left);   // written down: the logs may go
            settings::load(old.c_str());
            for (Key k : kFour) assert(settings::get_bool(k));
        }
        start("-mix", "logs/prev.log", "camera_aim = off\nsave_now = on\n");
        assert(!settings::get_bool(Key::CameraAim) && settings::get_bool(Key::SaveNow) && settings::get_bool(Key::JumpMomentum));
        start("-own", nullptr, "camera_aim = on\n");
        assert(settings::get_bool(Key::CameraAim) && !settings::get_bool(Key::JumpMomentum));
    }
    // From here on somebody who has played before.
    std::filesystem::create_directories(std::filesystem::path(argv[1]) / "logs");
    std::ofstream(std::filesystem::path(argv[1]) / "logs/prev.log") << "x";
    {   // An app hides the tabs while the game is open: the next save keeps that, and what the player changed in the game.
        const auto open = std::filesystem::path(argv[1]) / "open";
        std::filesystem::create_directories(open);
        std::ofstream(open / "mods.ini") << "hide_mod_tabs = off\ntesting = off\n";
        settings::load(open.c_str());
        std::ofstream(open / "mods.ini") << "hide_mod_tabs = on\ntesting = off\nvanilla = on\n";
        settings::set_bool(settings::Key::BoxTabs, true);
        assert(settings::save());
        settings::load(open.c_str());
        assert(settings::get_bool(settings::Key::HideModTabs) && settings::get_bool(settings::Key::Vanilla) && settings::get_bool(settings::Key::BoxTabs));
    }
    settings::load(argv[1]);
    // The retired switch: an old mods.ini that still has it on reads as before, and no row shows it.
    std::ofstream(std::filesystem::path(argv[1]) / "mods.ini") << "craft_range = on\nskip_build = on\n";
    settings::load(argv[1]);
    assert(settings::get_bool(Key::CraftRange));
    {   // a setting that is gone: skipped, the lines around it are read, and the next save leaves it out
        const std::filesystem::path d = std::filesystem::path(argv[1]) / "gone";
        std::filesystem::create_directory(d);
        std::ofstream(d / "mods.ini") << "link_interact_everywhere = off\ncraft_search = on\n";
        settings::load(d.c_str());
        assert(settings::get_bool(Key::CraftSearch) && settings::save());
        std::ifstream in(d / "mods.ini");
        const std::string text{std::istreambuf_iterator<char>(in), {}};
        assert(text.find("craft_search = on") != std::string::npos && text.find("link_interact") == std::string::npos);
        settings::load(argv[1]);
    }
    {   // file_bool: the boot's read of Testing features (o2n_mods_want_log), before the mods load; changes no setting
        const std::filesystem::path d = std::filesystem::path(argv[1]) / "want-log";
        std::filesystem::create_directory(d);
        assert(!settings::file_bool(d.c_str(), Key::Testing));   // no mods.ini: the default (off)
        std::ofstream(d / "mods.ini") << "testing_other = on\ntesting = off\n";
        assert(!settings::file_bool(d.c_str(), Key::Testing));
        std::ofstream(d / "mods.ini") << "# x\n  testing   =   on\n";
        assert(settings::file_bool(d.c_str(), Key::Testing));
        std::ofstream(d / "mods.ini") << "testing = 1\ntesting = off\n";   // the last line wins, as in load()
        assert(!settings::file_bool(d.c_str(), Key::Testing));
        std::ofstream(d / "mods.ini") << "testing = true\n";
        assert(settings::file_bool(d.c_str(), Key::Testing) && !settings::get_bool(Key::Testing));
    }
    const auto& row = settings::row(Key::SkipBuild);
    assert(!std::strcmp(row.name, "skip_build") && std::strstr(row.note, "Retired"));
    auto& tab = options_detail::mods_tab();
    tab.open(nullptr);
    if (!std::strcmp(tab.label(0), "Page")) tab.pick(0, tab.shape(0).hi);   // the last page
    {
        int i = 0;
        while (i < tab.count() && std::strcmp(tab.label(i), "Skip building time (Y-Y)")) ++i;
        assert(i == tab.count());   // the Y-Y row is gone
    }
    // Testing tab: its own switch first, off by default; Finish crafting now, Auto-stack and the
    // Testing cheats only while it is on (as the screen shows it, before the screen commits).
    auto& te = options_detail::testing_rows_tab();
    // The Testing switch's row: row 0 while the tab is one page, row 1 below the Page row once it pages (PKP1.3-pre2: 9 rows and the
    // item editor's 3 add rows do not fit on one screen). Sets it as the screen does and returns its row afterwards.
    auto set_testing = [&](int v) {
        int at = -1;
        for (int k = 0; k < te.count() && at < 0; ++k)
            if (!std::strcmp(te.label(k), "Testing features")) at = k;
        if (at < 0 && !std::strcmp(te.label(0), "Page")) { te.store(); te.pick(0, 0); at = 1; }
        assert(at >= 0 && !std::strcmp(te.label(at), "Testing features"));
        te.cur[at] = v;
        te.store();
        return options_detail::pick_keep(te, at, v);
    };
    te.open(nullptr);
    assert(!settings::get_bool(Key::Testing) && te.count() == 1 && !std::strcmp(te.label(0), "Testing features"));
    assert(te.shape(0).use == options_detail::Use::Rows && std::strlen(settings::row(Key::Testing).note) < 160);
    assert(!options_detail::mods_testing_on());
    // Testing on: 45 rows, 9 a page and a last page for the item editor's add rows; the switch keeps the cursor.
    assert(set_testing(1) == 1 && !std::strcmp(te.label(0), "Page") && te.shape(0).hi == 5 && options_detail::mods_testing_on());
    {
        const char* want[] = {"Testing features", "Free Crafting", "Free Building", "Gathering Boost",
                              "Bigger Stacks", "Longer Food Power-Ups", "Auto-stack", "Cheaters Chest",
                              "Bigger Portal Pod", "Auto-Run", "Faster walking", "Go home when stuck",
                              "Undo Last Block", "Weather", "Time of day", "Longer days", "Text speed",
                              "Skip Movies", "Play as a Resident", "Resident Battle", "Camera Distance",
                              "Building Camera", "Free Photo Camera", "Color Presets", "Colorblind Assist",
                              "Hide Screen Info", "Your Own Music", "Minimap", "Look-At Info", "Resident Finder",
                              "Pokedex Teleport", "Legendary Tracker", "Item Finder", "What's Missing",
                              "Daily Checklist", "Achievements", "Finish crafting now", "Complete item list",
                              "Learn all moves", "Max friendship", "Unlock emotes and photo styles",
                              "Learn all recipes", "Complete the Pokedex", "Complete the habitats",
                              "Complete the cooking list"};
        int k = 0;
        for (int pg = 0; pg < 6; ++pg) {
            te.store();
            te.pick(0, pg);
            assert(pg == 5 ? te.count() == 1 : te.count() > 1);   // the last page is left to the add rows
            for (int r = 1; r < te.count(); ++r) assert(!std::strcmp(te.label(r), want[k++]));
        }
        assert(k == 45);
        te.store();
        te.pick(0, 0);
    }
    te.commit(nullptr);
    te.accept();
    assert(settings::get_bool(Key::Testing));
    {   // "Cheat: Building time skip": an action row, Not used / Use now, then the result
        using options_detail::Use;
        using skip_build::g_finish_calls;
        auto& tab = options_detail::cheat_rows_tab();   // behind the Cheats switch (out of Testing since PKP1.4)
        tab.open(nullptr);
        tab.cur[0] = 1;
        tab.store();
        tab.pick(0, 1);
        int i = 0;
        while (i < tab.count() && std::strcmp(tab.label(i), "Cheat: Building time skip")) ++i;
        assert(i < tab.count() && tab.shape(i).use == Use::Press);
        assert(std::strstr(tab.desc(i), "Use now") && std::strstr(tab.desc(i), "host") && std::strlen(tab.desc(i)) < 160);
        char b[64];
        assert(std::string(tab.value_text(i, tab.cur[i], b, sizeof b)) == "Not used");
        assert(std::string(tab.value_text(i, 1, b, sizeof b)) == "Use now");
        assert(std::strstr(tab.desc(i), "started"));   //: only buildings whose construction started
        skip_build::g_finish_text = "Not started yet";   // the row shows the skip's own reason (issue #4 report)
        tab.press(nullptr, i, 1);
        assert(g_finish_calls == 1 && std::string(tab.value_text(i, tab.cur[i], b, sizeof b)) == "Not started yet");
        skip_build::g_finish_result = true;
        skip_build::g_finish_text = "Done; needs a builder";
        tab.press(nullptr, i, 1);
        assert(g_finish_calls == 2 && std::string(tab.value_text(i, tab.cur[i], b, sizeof b)) == "Done; needs a builder");
        tab.commit(nullptr);   // an action saves nothing and does not run again
        tab.accept();
        assert(g_finish_calls == 2 && settings::get_bool(Key::CraftRange));
        assert(settings::save());
        settings::load(argv[1]);
        assert(settings::get_bool(Key::CraftRange) && settings::get_bool(Key::Cheats));
        settings::set_bool(Key::Cheats, false);
        tab.open(nullptr);
        assert(tab.count() == 2);   // the switch and the item editor's
    }

    {   // "Finish crafting now": an action row, same shape as Building time skip
        using options_detail::Use;
        auto& tab = te;
        int i = 0;
        while (i < tab.count() && std::strcmp(tab.label(i), "Finish crafting now")) ++i;
        for (int pg = 0; i == tab.count() && pg <= tab.shape(0).hi; ++pg) {   // on another page
            tab.store(); tab.pick(0, pg);
            i = 0;
            while (i < tab.count() && std::strcmp(tab.label(i), "Finish crafting now")) ++i;
        }
        assert(i < tab.count() && tab.shape(i).use == Use::Press);
        const std::string d = tab.desc(i);
        assert(d.find("Testing") != std::string::npos && d.find("Use now") != std::string::npos && d.size() < 160);
        char b[64];
        assert(std::string(tab.value_text(i, tab.cur[i], b, sizeof b)) == "Not used");
        tab.press(nullptr, i, 1);
        assert(finish_craft::g_craft_calls == 1 && std::string(tab.value_text(i, tab.cur[i], b, sizeof b)) == "No change");
        finish_craft::g_craft_result = true;
        tab.press(nullptr, i, 1);
        assert(finish_craft::g_craft_calls == 2 && std::string(tab.value_text(i, tab.cur[i], b, sizeof b)) == "Done");
        tab.commit(nullptr);
        tab.accept();
        assert(finish_craft::g_craft_calls == 2);
    }
    {   // Auto-stack: a Bool row of the Testing tab, off by default, saved and loaded, note under 160 chars
        auto& tab = te;
        tab.open(nullptr);
        int k = 0;
        while (k < tab.count() && std::strcmp(tab.label(k), "Auto-stack")) ++k;
        assert(k < tab.count());
        assert(!settings::get_bool(Key::AutoStack) && !tab.cur[k]);
        assert(std::strlen(settings::row(Key::AutoStack).note) < 160 && std::strstr(settings::row(Key::AutoStack).note, "Testing"));
        tab.cur[k] = 1;
        tab.commit(nullptr);
        tab.accept();
        assert(settings::get_bool(Key::AutoStack) && settings::save());
        settings::load(argv[1]);
        assert(settings::get_bool(Key::AutoStack));
        std::ofstream(std::filesystem::path(argv[1]) / "mods.ini") << "auto_stack = off\ntesting = on\n";
        settings::load(argv[1]);
        assert(!settings::get_bool(Key::AutoStack) && settings::get_bool(Key::Testing));
        tab.open(nullptr);
    }
    // 2026-12-18 menu pass: a switch other rows need shows or hides them at once; action rows say Left / Right, then their result.
    auto find = [&](const char* label) {   // turns to the page that holds it (the Page row, when there is one, is row 0)
        const bool paged = !std::strcmp(tab.label(0), "Page");
        const int pages = paged ? tab.shape(0).hi + 1 : 1;
        for (int p = 0; p < pages; ++p) {
            if (paged) { tab.store(); tab.pick(0, p); }
            for (int k = 0; k < tab.count(); ++k)
                if (!std::strcmp(tab.label(k), label)) return k;
        }
        return -1;
    };
    auto value = [&](int k) {
        static char b[64];
        return std::string(tab.value_text(k, tab.cur[k], b, sizeof b));
    };
    using options_detail::TabModel;
    using options_detail::Use;
    auto find_in = [&](TabModel& m, const char* label) {   // turns to the page that holds it
        const bool paged = !std::strcmp(m.label(0), "Page");
        const int pages = paged ? m.shape(0).hi + 1 : 1;
        for (int p = 0; p < pages; ++p) {
            if (paged) { m.store(); m.pick(0, p); }
            for (int k = 0; k < m.count(); ++k)
                if (!std::strcmp(m.label(k), label)) return k;
        }
        return -1;
    };
    auto value_in = [&](TabModel& m, int k) { static char b[64]; return std::string(m.value_text(k, m.cur[k], b, sizeof b)); };

    // Mods without the Testing rows: 9 rows on one page. Box tabs on makes 11, more than kMaxRows (10): two pages, and the switch and the
    // two rows it shows stay together on the page on screen.
    {
        tab.open(nullptr);
        assert(std::strcmp(tab.label(0), "Page") && tab.count() == 9);
        assert(find("Skip the title") >= 0 && !settings::get_bool(Key::TitleSkip) && std::strlen(settings::row(Key::TitleSkip).note) < 160);
        int bt = 0;
        while (std::strcmp(tab.label(bt), "Box tabs")) ++bt;
        tab.cur[bt] = 1;
        tab.store();
        options_detail::pick_keep(tab, bt, 1);
        assert(!std::strcmp(tab.label(0), "Page") && tab.shape(0).hi == 1 && tab.cur[0] == 0 && tab.count() == 10);
        assert(!std::strcmp(tab.label(bt + 1), "Box tabs") && !std::strcmp(tab.label(bt + 2), "Box tab pages") &&
               !std::strcmp(tab.label(bt + 3), "Big box tabs") && tab.cur[bt + 1] == 1);
        assert(find("Crafting range") == 1 && find("Skip the title") == 2 && tab.count() == 3);
        assert(find("Finish crafting now") < 0 && find("Auto-stack") < 0 && find("Building time skip") < 0);   // Testing tab
        tab.revert();
        tab.open(nullptr);
    }

    // Mods: settings only; the cheats have their own tab.
    tab.open(nullptr);
    assert(find("Cheats") < 0 && find("Cheat: Add coins") < 0);
    assert(find("Box tab pages") < 0);   // Box tabs off by default
    {   //: a switch with one value is one slider, Off first (no "strength" / "reach" rows)
        assert(find("Jump momentum strength") < 0 && find("Camera aim reach") < 0);
        const int jump = find("Jump momentum"), aim = find("Camera aim");
        assert(jump >= 0 && aim >= 0 && tab.shape(jump).choices == 0 && tab.shape(jump).use == Use::Value);
        auto at = [&](int k, int pos) { char b[32]; return std::string(tab.value_text(k, pos, b, sizeof b)); };
        assert(tab.shape(jump).hi == 4 && at(jump, 0) == "Off" && at(jump, 1) == "25%" && at(jump, 4) == "100%");
        assert(tab.shape(aim).hi == 5 && at(aim, 0) == "Off" && at(aim, 1) == "Game's own reach" && at(aim, 2) == "+1 cell" &&
               at(aim, 5) == "+4 cells");
        assert(tab.cur[jump] == 4 && tab.def(jump) == 0 && tab.cur[aim] == 1 && tab.def(aim) == 0);   // on (played before), 100 %, reach 0; reset: off
        assert(std::strstr(tab.desc(jump), "Off") && std::strstr(tab.desc(aim), "extra cells"));
        tab.cur[jump] = 2;   // 50 %
        tab.cur[aim] = 0;    // Off: the reach is kept
        tab.commit(nullptr);
        tab.accept();
        assert(settings::get_bool(Key::JumpMomentum) && settings::get_double(Key::JumpMomentumStrength) == 0.5);
        assert(!settings::get_bool(Key::CameraAim) && settings::get_double(Key::CameraAimReach) == 0);
        tab.open(nullptr);
        assert(tab.cur[find("Jump momentum")] == 2 && tab.cur[find("Camera aim")] == 0);
        tab.cur[find("Jump momentum")] = 0;
        tab.cur[find("Camera aim")] = 3;   // +2 cells
        tab.commit(nullptr);
        tab.accept();
        assert(!settings::get_bool(Key::JumpMomentum) && settings::get_double(Key::JumpMomentumStrength) == 0.5);
        assert(settings::get_bool(Key::CameraAim) && settings::get_double(Key::CameraAimReach) == 2);
        tab.open(nullptr);
        tab.cur[find("Jump momentum")] = 4;
        tab.cur[find("Camera aim")] = 1;
        tab.commit(nullptr);
        tab.accept();
        assert(settings::get_bool(Key::JumpMomentum) && settings::get_double(Key::JumpMomentumStrength) == 1.0);
        assert(settings::get_bool(Key::CameraAim) && settings::get_double(Key::CameraAimReach) == 0);
        tab.open(nullptr);
    }
    const int box = find("Box tabs");
    assert(tab.shape(box).use == Use::Rows);
    {   // the cursor stays on the switch, on or off, for every parent switch: pick_keep() (what the screen uses) names its new row
        for (const char* name : {"Box tabs"})
            for (int v : {1, 0, 1, 0}) {
                const int at = find(name);
                assert(at >= 0);
                const bool paged_before = !std::strcmp(tab.label(0), "Page");
                tab.cur[at] = v;
                tab.store();
                const int after = options_detail::pick_keep(tab, at, v);
                assert(after >= 0 && !std::strcmp(tab.label(after), name));
                if (!paged_before && !std::strcmp(tab.label(0), "Page")) assert(after != at);   // a Page row came above it
            }
    }
    tab.revert();
    tab.open(nullptr);
    assert(!tab.changed());

    // Cheats tab: the switch first, its rows only while it is on.
    auto& ch = options_detail::cheat_rows_tab();
    ch.open(nullptr);
    assert(ch.count() == 2 && !std::strcmp(ch.label(0), "Cheats") && ch.shape(0).use == Use::Rows);
    assert(!std::strcmp(ch.label(1), "Item editor") && ch.shape(1).use == Use::Rows);   // its rows follow it (JoinTab)
    assert(find("Item editor") < 0);                                                    // no longer in Mods
    ch.cur[0] = 1;
    ch.store();
    assert(options_detail::pick_keep(ch, 0, 1) == 0 && ch.count() == 7);       // cursor stays on Cheats, 5 cheats appear below
    assert(!std::strcmp(ch.label(6), "Item editor"));
    assert(find_in(ch, "Cheat: Unlock all recipes") < 0 && find_in(ch, "Cheat: Weather") < 0);   // the Testing tab's
    const int water = find_in(ch, "Cheat: Water Gun area"), coins = find_in(ch, "Cheat: Add coins");
    assert(coins == 1 && water >= 0 && ch.shape(coins).use == Use::Value);       // a slider
    assert(value_in(ch, coins) == "None" && value_in(ch, water) == "Game's own");
    {   // Water Gun area: a slider, set when the screen commits
        assert(ch.shape(water).use == Use::Value && ch.shape(water).choices == 0 && ch.shape(water).hi == 4);
        char b[32];
        assert(std::string(ch.value_text(water, 2, b, sizeof b)) == "50 cells" && std::string(ch.value_text(water, 4, b, sizeof b)) == "100 cells");
        assert(std::strstr(ch.desc(water), "leave Settings"));
    }
    assert(std::strstr(ch.desc(coins), "how many") && std::strstr(ch.desc(coins), "leave Settings"));
    {   // the slider names each amount; nothing is added until the screen commits
        const int hi = ch.shape(coins).hi;
        auto at = [&](int pos) { char b[32]; return std::string(ch.value_text(coins, pos, b, sizeof b)); };
        assert(at(0) == "None" && at(3) == "+1,000" && at(6) == "+50,000" && at(hi - 1) == "+500,000" && at(hi) == "Up to the limit");
        ch.cur[coins] = 4;   // +5,000
        ch.cur[water] = 3;   // 75 cells
        ch.store();
        assert(nxrt::games::pkp::cheats::g_water_sets == 0);
        assert(nxrt::games::pkp::cheats::g_coin_calls == 0 && ch.changed());
    }
    {   // every cheat row has the prefix and a note of its own, and the Cheats note explains them
        int cheats = 0;
        for (int k = 0; k < ch.count(); ++k)
            if (!std::strncmp(ch.label(k), "Cheat: ", 7)) {
                ++cheats;
                assert(ch.desc(k) && std::strlen(ch.desc(k)) > 20 && std::strlen(ch.desc(k)) < 160);
            }
        assert(cheats == 5);
        const int pp = find_in(ch, "Cheat: Refill PP");
        char b[32];
        assert(ch.shape(pp).use == Use::Press && value_in(ch, pp) == "Not used" && std::string(ch.value_text(pp, 1, b, sizeof b)) == "Use now");
        ch.press(nullptr, pp, 1);
        assert(value_in(ch, pp) == "No change");                                    // the fake cheat changes nothing
        assert(std::strstr(settings::row(Key::Cheats).note, "at once") && std::strstr(settings::row(Key::Cheats).note, "Add coins"));
    }
    {   // leaving Settings adds the chosen amount once; the next visit starts at None
        using nxrt::games::pkp::cheats::g_coins_added;
        ch.commit(nullptr);
        ch.accept();
        assert(g_coins_added == 5000 && nxrt::games::pkp::cheats::g_coin_calls == 1 && settings::get_bool(Key::Cheats));
        assert(nxrt::games::pkp::cheats::g_water == 75 && nxrt::games::pkp::cheats::g_water_sets == 1);
        ch.commit(nullptr);
        assert(nxrt::games::pkp::cheats::g_coin_calls == 1);   // committing again adds nothing
        ch.open(nullptr);
        const int k = find_in(ch, "Cheat: Add coins");
        assert(k >= 0 && ch.cur[k] == 0 && value_in(ch, k) == "None");
        ch.cur[k] = 2;   // +500 chosen, then B: nothing is added
        ch.store();
        ch.revert();
        assert(nxrt::games::pkp::cheats::g_coin_calls == 1);
    }
    {   // Cheats off: B on the switch hides the rows again
        ch.open(nullptr);
        ch.cur[0] = 0;
        ch.store();
        assert(options_detail::pick_keep(ch, 0, 0) == 0 && ch.count() == 2);
        ch.revert();
        assert(ch.count() == 7 && !ch.changed());
    }
    {   // the real item editor, Stacks (Cheats tab): Item, New count; Add (Testing tab): Item list, Item to add, Add count
        using namespace nxrt::games::pkp;
        auto& it = options_detail::items_tab();
        auto& ad = options_detail::add_items_tab();
        char b[80];
        it.open(nullptr);
        assert(it.count() == 1 && it.shape(0).use == Use::ReadOnly);   // not editable: one row that says why
        ch.open(nullptr);
        const int ie = find_in(ch, "Item editor");
        ch.cur[ie] = 1;   // the Cheats tab shows Item editor on: the real tab reads it as on
        ch.store();
        ch.pick(ie, 1);
        it.open(nullptr);   // no Ctx: the stand-in reads nothing, the tab stays closed
        assert(it.count() == 1);
        Ctx fake{};
        it.open(&fake);
        assert(it.count() == 2 && it.shape(0).use == Use::Value && it.shape(0).hi == 1);
        assert(!std::strcmp(it.label(0), "Item") && !std::strcmp(it.label(1), "New count"));
        assert(std::string(it.value_text(0, 1, b, sizeof b)) == "log x40" && std::string(it.value_text(1, 0, b, sizeof b)) == "Keep");
        it.cur[0] = 1;   // the second stack gets 7
        it.cur[1] = 7;
        it.commit(&fake);
        assert(item_edit::g_set_count == 7 && it.cur[1] == 0 && item_edit::g_added_id == 0);
        // Add: follows the Testing switch (on: settings and as the screen shows it), not Item editor
        // Only real items: the list holds the 249 named ids (1..250 without 151), 100 per page, read once.
        ad.open(&fake);
        assert(item_edit::g_list_calls == 1);
        assert(ad.count() == 3 && ad.shape(0).use == Use::Rows && ad.shape(0).hi == 2);
        assert(!std::strcmp(ad.label(0), "Item list") && !std::strcmp(ad.label(1), "Item to add") && !std::strcmp(ad.label(2), "Add count"));
        assert(std::string(ad.value_text(0, 0, b, sizeof b)) == "Items 1-100" && std::string(ad.value_text(0, 1, b, sizeof b)) == "Items 101-201");
        assert(std::string(ad.value_text(0, 2, b, sizeof b)) == "Items 202-250");
        ad.pick(0, 2);   // the last page: 49 items
        assert(ad.cur[0] == 2 && ad.shape(1).hi == 48);
        ad.open(&fake);   // opened again: the list is not read again
        assert(item_edit::g_list_calls == 1);
        ad.pick(0, 1);   // ids 101..201 (151 is not offered)
        assert(ad.cur[0] == 1 && ad.cur[1] == 0 && ad.shape(1).hi == 99);
        assert(std::string(ad.value_text(1, 49, b, sizeof b)) == "Item");   // no draw Ctx: no name lookup
        options_detail::g_draw_ctx = &fake;
        assert(std::string(ad.value_text(1, 49, b, sizeof b)) == "wood chair (150)");
        assert(std::string(ad.value_text(1, 50, b, sizeof b)) == "thing (recipe 152)");   // 151, no name, is skipped
        assert(std::string(ad.value_text(1, 0, b, sizeof b)) == "thing (101)" && std::string(ad.value_text(2, 0, b, sizeof b)) == "None");
        options_detail::g_draw_ctx = nullptr;
        ad.cur[1] = 49;
        ad.cur[2] = 12;
        ad.commit(&fake);
        assert(item_edit::g_added_id == 150 && item_edit::g_added_count == 12 && item_edit::g_add_on && ad.cur[2] == 0 &&
               ad.cur[0] == 1 && ad.cur[1] == 49);
        ch.revert();
    }
    {   // the Cheats tab is the cheat rows joined with the item editor's rows, shown while Item editor is on
        options_detail::JoinTab join(&options_detail::cheat_rows_tab, &fake_bag, &fake_bag_on);
        join.open(nullptr);
        const int na = ch.count();
        assert(join.count() == na);                                    // Item editor off: no bag rows
        const int ie = find_in(join, "Item editor");
        join.cur[ie] = 1;
        join.store();
        g_bag_on = true;                                               // the switch as the screen shows it
        assert(options_detail::pick_keep(join, ie, 1) == ie && join.count() == na + 2);
        assert(!std::strcmp(join.label(na), "Item") && !std::strcmp(join.label(na + 1), "New count"));
        join.cur[na + 1] = 7;                                          // a new count, on the bag's row
        join.commit(nullptr);
        assert(g_bag.committed == 7 && settings::get_bool(Key::ItemEditor));
        join.accept();
        assert(!join.changed());
        join.cur[ie] = 0;                                              // off again: the bag rows go
        join.store();
        g_bag_on = false;
        assert(options_detail::pick_keep(join, ie, 0) == ie && join.count() == na);
        join.revert();
    }
    {   // Testing cheat Weather (slider, applied on commit) passes the switch as the screen shows it (recipes: Complete the catalogue)
        using namespace nxrt::games::pkp::cheats;
        te.open(nullptr);
        const int wt = find_in(te, "Weather");
        char b[32];
        assert(wt >= 0 && te.shape(wt).use == Use::Value && te.shape(wt).hi == 4);
        assert(!std::strncmp(te.desc(wt), "Testing cheat.", 14));
        assert(value_in(te, wt) == "Game's own");
        assert(std::string(te.value_text(wt, 1, b, sizeof b)) == "Clear (1)" && std::string(te.value_text(wt, 3, b, sizeof b)) == "Rain (3)");
        te.cur[wt] = 3;
        te.store();
        assert(g_weather_sets == 0);   // nothing until the screen commits
        te.commit(nullptr);
        te.accept();
        assert(g_weather == 3 && g_weather_sets == 1 && g_last_on);
        te.open(nullptr);   // the slider shows the weather held now; an unchanged slider calls nothing
        assert(te.cur[find_in(te, "Weather")] == 3);
        te.commit(nullptr);
        te.accept();
        assert(g_weather_sets == 1);
        assert(set_testing(0) == 0 && te.count() == 1);   // Testing off with a weather held: its rows go and the weather is given back once
        te.commit(nullptr);
        te.accept();
        assert(g_weather == 0 && g_weather_sets == 2 && !settings::get_bool(Key::Testing));
        te.commit(nullptr);
        assert(g_weather_sets == 2);
    }
    {   // Max friendship (PKP1.3-pre2): a Testing action row, passes the switch as the screen shows it
        using namespace nxrt::games::pkp::cheats;
        te.open(nullptr);
        set_testing(1);
        const int mf = find_in(te, "Max friendship");
        assert(mf >= 0 && te.shape(mf).use == Use::Press && value_in(te, mf) == "Not used");
        assert(!std::strncmp(te.desc(mf), "Testing cheat.", 14) && std::strlen(te.desc(mf)) < 160 && std::strstr(te.desc(mf), "met") &&
               std::strstr(te.desc(mf), "nearby"));
        g_last_on = false;
        te.press(nullptr, mf, 1);
        assert(g_friend_calls == 1 && g_last_on && value_in(te, mf) == "No change");
        te.press(nullptr, mf, 1);
        assert(g_friend_calls == 2 && value_in(te, mf) == "Done");
        set_testing(0);
        te.commit(nullptr);
        te.accept();
        assert(!settings::get_bool(Key::Testing) && te.count() == 1 && g_friend_calls == 2);
    }
    {   // Issue #4: emotes with photo styles in one row (both always run), a row per list of the catalogue; Testing actions that pass the switch as the screen shows it
        using namespace nxrt::games::pkp::cheats;
        te.open(nullptr);
        set_testing(1);
        struct { const char* row; int* calls[2]; } rows[] = {
            {"Unlock emotes and photo styles", {&g_emote_calls, &g_style_calls}},
            {"Learn all recipes", {&g_recipe_calls, &g_recipe_calls}},
            {"Complete the Pokedex", {&g_list_calls[0], &g_list_calls[0]}},
            {"Complete the habitats", {&g_list_calls[1], &g_list_calls[1]}},
            {"Complete the cooking list", {&g_list_calls[2], &g_list_calls[2]}}};
        for (const auto& want : rows) {
            const int r = find_in(te, want.row);
            assert(r >= 0 && te.shape(r).use == Use::Press && value_in(te, r) == "Not used");
            assert(!std::strncmp(te.desc(r), "Testing cheat.", 14) && std::strlen(te.desc(r)) < 160 && std::strstr(te.desc(r), "backup"));
            g_last_on = false;
            te.press(nullptr, r, 1);
            assert(*want.calls[0] == 1 && *want.calls[1] == 1 && g_last_on && value_in(te, r) == "No change");
            te.press(nullptr, r, 1);
            assert(*want.calls[0] == 2 && *want.calls[1] == 2 && value_in(te, r) == "Done");
        }
        set_testing(0);
        te.commit(nullptr);
        te.accept();
        assert(!settings::get_bool(Key::Testing) && te.count() == 1);
    }
    {   // Text speed: a 4-value choice of the Testing tab, off (Game's own) by default, set on commit, saved and loaded
        te.open(nullptr);
        set_testing(1);
        const int ts = find_in(te, "Text speed");
        char b[32];
        assert(ts >= 0 && te.shape(ts).use == Use::Value && te.shape(ts).choices == 4 && te.shape(ts).hi == 3);
        assert(settings::get_int(Key::TextSpeed) == 0 && settings::row(Key::TextSpeed).opt_in && value_in(te, ts) == "Game's own");
        const char* names[] = {"Game's own", "Fast", "Faster", "Instant"};
        for (int k = 0; k < 4; ++k) assert(std::string(te.value_text(ts, k, b, sizeof b)) == names[k]);
        assert(!std::strncmp(te.desc(ts), "Testing.", 8) && std::strlen(te.desc(ts)) < 160 && std::strstr(te.desc(ts), "waits"));
        assert(std::strlen(settings::row(Key::TextSpeed).note) < 160);
        te.cur[ts] = 2;
        te.store();
        assert(settings::get_int(Key::TextSpeed) == 0);   // nothing until the screen commits
        te.commit(nullptr);
        te.accept();
        assert(settings::get_int(Key::TextSpeed) == 2 && settings::save());
        settings::load(argv[1]);
        assert(settings::get_int(Key::TextSpeed) == 2);
        te.open(nullptr);
        assert(te.cur[find_in(te, "Text speed")] == 2);
        te.cur[find_in(te, "Text speed")] = 0;   // back to the game's own
        te.commit(nullptr);
        te.accept();
        set_testing(0);
        te.commit(nullptr);
        te.accept();
        assert(settings::get_int(Key::TextSpeed) == 0 && !settings::get_bool(Key::Testing));
    }
    {   // Time of day (PKP1.3-pre2): Game's own, then every hour from 6:00; asked on commit, then Game's own again
        using options_detail::g_hour;
        using options_detail::g_hour_calls;
        set_testing(1);   // Testing on again (the block above left it off)
        te.commit(nullptr);
        te.accept();
        const int hr = find_in(te, "Time of day");
        char b[32];
        assert(hr > 0 && (hr + 1 == te.count() || !std::strcmp(te.label(hr + 1), "Longer days")));   // Longer days follows it
        assert(te.shape(hr).use == Use::Value && te.shape(hr).lo == 0 && te.shape(hr).hi == 24 && te.def(hr) == 0);
        assert(value_in(te, hr) == "Game's own");
        assert(std::string(te.value_text(hr, 1, b, sizeof b)) == "6:00" && std::string(te.value_text(hr, 7, b, sizeof b)) == "12:00");
        assert(std::string(te.value_text(hr, 18, b, sizeof b)) == "23:00" && std::string(te.value_text(hr, 19, b, sizeof b)) == "0:00");
        assert(std::string(te.value_text(hr, 24, b, sizeof b)) == "5:00");
        const std::string d = te.desc(hr);
        assert(!d.compare(0, 14, "Testing cheat.") && d.size() < 160 && d.find("pause menu") != std::string::npos);
        assert(d.find("Time tab") != std::string::npos);
        te.cur[hr] = 10;   // 15:00
        te.store();
        assert(g_hour_calls == 0 && te.changed());   // nothing until the screen commits
        te.commit(nullptr);
        te.accept();
        assert(g_hour == 15 && g_hour_calls == 1);
        assert(te.cur[hr] == 0 && value_in(te, hr) == "Game's own" && !te.changed());   // asked once: back to Game's own
        te.commit(nullptr);
        te.accept();
        assert(g_hour_calls == 1);   // an unchanged slider asks nothing
        te.open(nullptr);
        assert(te.cur[find_in(te, "Time of day")] == 0);
        te.cur[find_in(te, "Time of day")] = 19;   // 0:00, then the screen discarded: nothing asked
        te.store();
        te.revert();
        te.commit(nullptr);
        te.accept();
        assert(g_hour_calls == 1);
        te.cur[find_in(te, "Time of day")] = 3;   // 8:00 picked, but Testing switched off in the same visit: nothing asked
        te.store();
        set_testing(0);
        te.commit(nullptr);
        te.accept();
        assert(g_hour_calls == 1 && !settings::get_bool(Key::Testing) && te.count() == 1);
    }
    {   // Faster walking: a Testing slider, Game's own then 125..200 %, off by default, set on commit, saved and loaded
        te.open(nullptr);
        set_testing(1);   // Testing on again (the Weather block above turned it off)
        te.commit(nullptr);
        te.accept();
        const int ws = find_in(te, "Faster walking");
        char b[32];
        assert(ws >= 0 && te.shape(ws).use == Use::Value && te.shape(ws).lo == 0 && te.shape(ws).hi == 4);
        assert(settings::get_int(Key::WalkSpeed) == 100 && settings::row(Key::WalkSpeed).opt_in && te.def(ws) == 0 && te.cur[ws] == 0);
        assert(!std::strncmp(te.desc(ws), "Testing.", 8) && std::strstr(te.desc(ws), "Link Play") && std::strlen(te.desc(ws)) < 160);
        assert(std::strlen(settings::row(Key::WalkSpeed).note) < 160);
        const char* want[] = {"Game's own", "125%", "150%", "175%", "200%"};
        for (int p = 0; p < 5; ++p) assert(std::string(te.value_text(ws, p, b, sizeof b)) == want[p]);
        te.cur[ws] = 2;
        te.store();
        assert(settings::get_int(Key::WalkSpeed) == 100);   // nothing until the screen commits
        te.commit(nullptr);
        te.accept();
        assert(settings::get_int(Key::WalkSpeed) == 150 && settings::save());
        settings::load(argv[1]);
        assert(settings::get_int(Key::WalkSpeed) == 150);
        te.open(nullptr);
        assert(te.cur[find_in(te, "Faster walking")] == 2);
        te.cur[find_in(te, "Faster walking")] = 4;
        te.commit(nullptr);
        te.accept();
        assert(settings::get_int(Key::WalkSpeed) == 200);
        te.cur[find_in(te, "Faster walking")] = 0;   // back to the game's own
        te.commit(nullptr);
        te.accept();
        assert(settings::get_int(Key::WalkSpeed) == 100);
        std::ofstream(std::filesystem::path(argv[1]) / "mods.ini") << "walk_speed = 500\ntesting = on\n";   // out of range: clamped
        settings::load(argv[1]);
        assert(settings::get_int(Key::WalkSpeed) == 200);
        settings::set_int(Key::WalkSpeed, 100);
        set_testing(0);   // Testing off again for the checks below
        te.commit(nullptr);
        te.accept();
        assert(!settings::get_bool(Key::Testing) && te.count() == 1);
    }
    {   // Complete item list (PKP1.3-pre2): the last Testing row, an action that passes the switch as the screen shows it
        using nxrt::games::pkp::cheats::g_items_calls;
        using nxrt::games::pkp::cheats::g_last_on;
        te.open(nullptr);
        set_testing(1);
        const int ci = find_in(te, "Complete item list");
        char b[32];
        assert(ci > 0 && !std::strcmp(te.label(ci + 1), "Learn all moves") && te.shape(ci).use == Use::Press && value_in(te, ci) == "Not used");
        assert(std::string(te.value_text(ci, 1, b, sizeof b)) == "Use now");
        const std::string d = te.desc(ci);
        assert(!d.compare(0, 14, "Testing cheat.") && d.size() < 160 && d.find("bag") != std::string::npos);
        g_last_on = false;
        te.press(nullptr, ci, 1);
        assert(g_items_calls == 1 && g_last_on && value_in(te, ci) == "No change");   // on as the screen shows it, before the commit
        te.press(nullptr, ci, 1);
        assert(g_items_calls == 2 && value_in(te, ci) == "Done");
        set_testing(0);
        te.commit(nullptr);
        te.accept();
        assert(!settings::get_bool(Key::Testing) && te.count() == 1 && g_items_calls == 2);
    }
    {   // Learn all moves (PKP1.3-pre2): a Testing action row, last in the tab, passing the switch as the screen shows it
        using cheats::g_move_calls;
        te.open(nullptr);
        set_testing(1);   // pressed before the screen commits: the switch as shown (on) is passed
        const int lm = find_in(te, "Learn all moves");
        assert(lm > 0 && !std::strcmp(te.label(lm + 1), "Max friendship") && te.shape(lm).use == Use::Press && value_in(te, lm) == "Not used");
        assert(!std::strncmp(te.desc(lm), "Testing cheat.", 14) && std::strlen(te.desc(lm)) < 160);
        cheats::g_last_on = false;
        te.press(nullptr, lm, 1);
        assert(g_move_calls == 1 && cheats::g_last_on && value_in(te, lm) == "No change");
        te.press(nullptr, lm, 1);
        assert(g_move_calls == 2 && value_in(te, lm) == "Done");
        set_testing(0);
        te.commit(nullptr);
        te.accept();
        assert(!settings::get_bool(Key::Testing) && te.count() == 1 && g_move_calls == 2);
    }
    {   // Gathering Boost: Off, 2x, 3x, 5x, off by default, set on commit
        te.open(nullptr);
        set_testing(1);
        te.commit(nullptr);
        te.accept();
        const int gb = find_in(te, "Gathering Boost");
        assert(gb > 0 && te.shape(gb).use == Use::Value && te.shape(gb).hi == 3 && te.cur[gb] == 0 && te.def(gb) == 0);
        assert(settings::get_int(Key::GatheringBoost) == 1 && std::strlen(te.desc(gb)) < 160 && std::strlen(settings::row(Key::GatheringBoost).note) < 160);
        const char* want[] = {"Off", "2x", "3x", "5x"};
        const int times[] = {1, 2, 3, 5};
        for (int p = 3; p >= 0; --p) {
            char b[32];
            assert(!std::strcmp(te.value_text(gb, p, b, sizeof b), want[p]));
            te.cur[gb] = p;
            te.commit(nullptr);
            te.accept();
            assert(settings::get_int(Key::GatheringBoost) == times[p]);
        }
        set_testing(0);
        te.commit(nullptr);
        te.accept();
    }
    {   // Legendary Tracker: off by default; on, its description is what it found, or its note while it has nothing to say
        te.open(nullptr);
        set_testing(1);
        const int lt = find_in(te, "Legendary Tracker");
        const char* note = settings::row(Key::LegendaryTracker).note;
        assert(lt > 0 && te.def(lt) == 0 && te.cur[lt] == 0 && settings::row(Key::LegendaryTracker).opt_in && std::strlen(note) < 160);
        legendary::g_status = "found";
        assert(te.desc(lt) == note);
        te.cur[lt] = 1;
        assert(te.desc(lt) == legendary::g_status);
        legendary::g_status = nullptr;
        assert(te.desc(lt) == note);
        te.cur[lt] = 0;
        set_testing(0);
    }
    {   // Resident Finder: the same, with where the resident is
        te.open(nullptr);
        set_testing(1);
        const int rf = find_in(te, "Resident Finder");
        const char* note = settings::row(Key::ResidentFinder).note;
        assert(rf > 0 && te.def(rf) == 0 && te.cur[rf] == 0 && settings::row(Key::ResidentFinder).opt_in && std::strlen(note) < 160);
        legendary::g_status = "found";
        assert(te.desc(rf) == note);
        te.cur[rf] = 1;
        assert(te.desc(rf) == legendary::g_status);
        legendary::g_status = nullptr;
        assert(te.desc(rf) == note);
        te.cur[rf] = 0;
        set_testing(0);
    }
    {   // Longer days (PKP1.3-pre2): a Testing slider, Game's own then 1.5x / 2x / 3x, off by default, set on commit
        te.open(nullptr);
        set_testing(1);
        te.commit(nullptr);
        te.accept();
        const int dl = find_in(te, "Longer days");
        char b[32];
        assert(dl > 0);   // the last row of its page
        assert(te.shape(dl).use == Use::Value && te.shape(dl).lo == 0 && te.shape(dl).hi == 3);
        assert(settings::get_int(Key::DayLength) == 100 && settings::row(Key::DayLength).opt_in && te.def(dl) == 0 && te.cur[dl] == 0);
        assert(!std::strncmp(te.desc(dl), "Testing.", 8) && std::strstr(te.desc(dl), "Link Play") && std::strlen(te.desc(dl)) < 160);
        assert(std::strlen(settings::row(Key::DayLength).note) < 160);
        const char* want[] = {"Game's own", "1.5x", "2x", "3x"};
        for (int p = 0; p < 4; ++p) assert(std::string(te.value_text(dl, p, b, sizeof b)) == want[p]);
        te.cur[dl] = 2;
        te.store();
        assert(settings::get_int(Key::DayLength) == 100);   // nothing until the screen commits
        te.commit(nullptr);
        te.accept();
        assert(settings::get_int(Key::DayLength) == 200 && settings::save());
        settings::load(argv[1]);
        assert(settings::get_int(Key::DayLength) == 200);
        te.open(nullptr);
        assert(te.cur[find_in(te, "Longer days")] == 2);
        te.cur[find_in(te, "Longer days")] = 1;
        te.commit(nullptr);
        te.accept();
        assert(settings::get_int(Key::DayLength) == 150);
        te.cur[find_in(te, "Longer days")] = 3;
        te.commit(nullptr);
        te.accept();
        assert(settings::get_int(Key::DayLength) == 300);
        te.cur[find_in(te, "Longer days")] = 0;   // back to the game's own
        te.commit(nullptr);
        te.accept();
        assert(settings::get_int(Key::DayLength) == 100);
        std::ofstream(std::filesystem::path(argv[1]) / "mods.ini") << "day_length = 900\ntesting = on\n";   // out of range: clamped
        settings::load(argv[1]);
        assert(settings::get_int(Key::DayLength) == 300);
        te.open(nullptr);
        assert(te.cur[find_in(te, "Longer days")] == 3);
        std::ofstream(std::filesystem::path(argv[1]) / "mods.ini") << "day_length = 250\ntesting = on\n";   // between: shown as 2x
        settings::load(argv[1]);
        te.open(nullptr);
        assert(te.cur[find_in(te, "Longer days")] == 2);
        settings::set_int(Key::DayLength, 100);
        te.open(nullptr);
        set_testing(0);
        te.commit(nullptr);
        te.accept();
        assert(!settings::get_bool(Key::Testing) && te.count() == 1);
        // The speed the runtime is asked for (day_length::wanted): the setting only with Testing on, in a world, outside Link Play.
        using day_length::wanted;
        assert(wanted(true, 200, true, false) == 200 && wanted(true, 150, true, false) == 150 && wanted(true, 900, true, false) == 300);
        assert(wanted(false, 200, true, false) == 100 && wanted(true, 200, false, false) == 100 && wanted(true, 200, true, true) == 100);
        assert(wanted(true, 100, true, false) == 100 && wanted(true, 50, true, false) == 100);
    }
    // Save now: Off, asks first (the default, also for a mods.ini from before), saves at once.
    {
        const std::filesystem::path f = std::filesystem::path(argv[1]) / "mods.ini";
        auto from = [&](const char* text) { std::ofstream(f) << text; settings::load(argv[1]); tab.open(nullptr); return tab.cur[find_in(tab, "Save now")]; };
        assert(from("save_now = on\n") == 1 && from("save_now = off\n") == 0 && from("save_now = off\nsave_now_at_once = on\n") == 0);
        assert(from("save_now_at_once = on\n") == 2 && from("cheats = off\n") == 1);
        const int row = find_in(tab, "Save now");
        char b[32];
        assert(tab.shape(row).hi == 2 && tab.def(row) == 0 && !std::strcmp(tab.value_text(row, 0, b, sizeof b), "Off"));
        assert(!std::strcmp(tab.value_text(row, 1, b, sizeof b), "Asks first") && !std::strcmp(tab.value_text(row, 2, b, sizeof b), "Saves at once"));
        tab.cur[row] = 2;
        tab.commit(nullptr);
        tab.accept();
        assert(settings::get_bool(Key::SaveNow) && settings::get_bool(Key::SaveNowAtOnce));
        // Hide the tabs: set by the apps, no row here; the game's own save keeps the line.
        assert(!settings::get_bool(Key::HideModTabs) && from("hide_mod_tabs = on\n") == 1);
        assert(settings::save());
        settings::load(argv[1]);
        assert(settings::get_bool(Key::HideModTabs));
        std::filesystem::remove(f);
        settings::load(argv[1]);
        tab.open(nullptr);
    }
    // Descriptions (not the earlier bug where rows showed other rows' texts): every row of every one of our tabs, in
    // every switch state, has a description of its own: present, not empty, under 160 chars, and no two rows of a tab share one. The
    // screen side (pkp_options.cpp) maps a tab's rows to slots that skip the game's fixed-text ids, the same for every tab.
    {
        auto check = [&](TabModel& m, const char* name) {
            assert(m.count() >= 1 && m.count() <= options_detail::kMaxRows);
            for (int k = 0; k < m.count(); ++k) {
                const char* d = m.desc(k);
                if (!d || !d[0] || std::strlen(d) >= 160) { std::printf("%s row %d (%s): bad description\n", name, k, m.label(k)); assert(false); }
                for (int j = 0; j < k; ++j)
                    if (!std::strcmp(d, m.desc(j))) { std::printf("%s rows %d and %d share a description\n", name, j, k); assert(false); }
            }
        };
        auto flip = [&](TabModel& m, const char* label, int v) {
            const int k = find_in(m, label);
            assert(k >= 0);
            m.cur[k] = v;
            m.store();
            options_detail::pick_keep(m, k, v);
        };
        Ctx fake{};
        auto& cj = options_detail::cheats_tab();
        auto& tj = options_detail::testing_tab();
        for (int pass = 0; pass < 2; ++pass) {   // pass 1: the bag can be read (the item editor's rows are all there)
            Ctx* c = pass ? &fake : nullptr;
            tab.open(c); check(tab, "Mods");
            flip(tab, "Box tabs", 1); check(tab, "Mods"); tab.revert();
            cj.open(c); check(cj, "Cheats");
            flip(cj, "Cheats", 1); check(cj, "Cheats");
            flip(cj, "Item editor", 1); cj.shown(c); check(cj, "Cheats");
            flip(cj, "Cheats", 0); check(cj, "Cheats");
            cj.revert();
            tj.open(c); check(tj, "Testing");
            flip(tj, "Testing features", 1); tj.shown(c); check(tj, "Testing");
            assert(tj.count() == options_detail::kMaxRows);   // page 1: Page and 9 rows
            tj.store(); tj.pick(0, tj.shape(0).hi); check(tj, "Testing");
            assert(tj.count() == (pass ? 4 : 2));   // the last page: Item list, Item to add, Add count (or one "why" row)
            if (pass) {   // a change there is kept on the other pages
                tj.cur[3] = 2;
                tj.store(); tj.pick(0, 0);
                assert(options_detail::add_items_tab().changed() && tj.hidden_changes());
                tj.store(); tj.pick(0, tj.shape(0).hi);
                assert(tj.cur[3] == 2);
                tj.cur[3] = tj.orig[3];
                tj.store();
                assert(!options_detail::add_items_tab().changed());
            }
            tj.store(); tj.pick(0, 0);
            flip(tj, "Testing features", 0); check(tj, "Testing");
            assert(tj.count() == 1);
            tj.revert();
        }
    }
    std::puts("skip_build_settings: all passed");
    return 0;
}
