// Exercise the real Mods tab and mods.ini with a new empty test directory. Since 2026-12-20 (issue #4) the Y-Y skip is retired and
// Mods has a "Building time skip" action row (skip_build::finish_all, a stand-in here).
// Build with -std=c++20 -Iinclude -Imods/pokopia and the two sources
// mods/pokopia/{pkp_settings.cpp,ui/pkp_options_mods.cpp}.
#include "core/pkp_settings.h"
#include "mods/pkp_cheats.h"
#include "mods/pkp_finish_craft.h"
#include "mods/pkp_skip_build.h"
#include "nxrt/host.h"
#include "ui/pkp_options_model.h"
#include <cassert>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

namespace nxrt {
const O2nModHost* g_host = nullptr;
}
namespace nxrt::games::pkp::cheats {
uint32_t g_coins_added = 0;
int g_coin_calls = 0;
bool add_coins(Ctx*, uint32_t n) { g_coins_added += n; ++g_coin_calls; return n != 0; }
bool refill_pp(Ctx*) { return false; }
bool refill_bag(Ctx*, int) { return false; }
int g_water = 0, g_water_sets = 0;
int water_area() { return g_water; }
void set_water_area(int a) { g_water = a; ++g_water_sets; }
}
namespace nxrt::games::pkp::skip_build {
bool g_finish_result = false;
int g_finish_calls = 0;
bool finish_all(Ctx*) { ++g_finish_calls; return g_finish_result; }
}

namespace nxrt::games::pkp::finish_craft {
bool g_craft_result = false;
int g_craft_calls = 0;
bool finish_all(Ctx*) { ++g_craft_calls; return g_craft_result; }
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
    settings::load(argv[1]);
    // The retired switch: an old mods.ini that still has it on reads as before, and no row shows it.
    std::ofstream(std::filesystem::path(argv[1]) / "mods.ini") << "craft_range = on\nskip_build = on\n";
    settings::load(argv[1]);
    assert(settings::get_bool(Key::CraftRange));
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
    {   // "Building time skip": an action row, Not used / Use now, then the result
        using options_detail::Use;
        using skip_build::g_finish_calls;
        int i = 0;
        while (i < tab.count() && std::strcmp(tab.label(i), "Building time skip")) ++i;
        assert(i < tab.count() && tab.shape(i).use == Use::Press);
        assert(std::strstr(tab.desc(i), "Use now") && std::strstr(tab.desc(i), "host") && std::strlen(tab.desc(i)) < 160);
        char b[64];
        assert(std::string(tab.value_text(i, tab.cur[i], b, sizeof b)) == "Not used");
        assert(std::string(tab.value_text(i, 1, b, sizeof b)) == "Use now");
        tab.press(nullptr, i, 1);
        assert(g_finish_calls == 1 && std::string(tab.value_text(i, tab.cur[i], b, sizeof b)) == "No change");
        skip_build::g_finish_result = true;
        tab.press(nullptr, i, 1);
        assert(g_finish_calls == 2 && std::string(tab.value_text(i, tab.cur[i], b, sizeof b)) == "Done");
        tab.commit(nullptr);   // an action saves nothing and does not run again
        tab.accept();
        assert(g_finish_calls == 2 && settings::get_bool(Key::CraftRange));
        assert(settings::save());
        settings::load(argv[1]);
        assert(settings::get_bool(Key::CraftRange));
    }

    {   // "Finish crafting now": an action row, same shape as Building time skip
        using options_detail::Use;
        int i = 0;
        while (i < tab.count() && std::strcmp(tab.label(i), "Finish crafting now")) ++i;
        if (i == tab.count() && !std::strcmp(tab.label(0), "Page")) {   // on the other page
            tab.store(); tab.pick(0, 0);
            i = 0;
            while (i < tab.count() && std::strcmp(tab.label(i), "Finish crafting now")) ++i;
        }
        assert(i < tab.count() && tab.shape(i).use == Use::Press);
        const std::string d = tab.desc(i);
        assert(d.find("Experimental") != std::string::npos && d.find("Use now") != std::string::npos && d.size() < 160);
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
    {   // Auto-stack: a Bool row right after Inventory auto-sort, off by default, saved and loaded, note under 160 chars
        tab.open(nullptr);
        int k = 0, a = 0;
        const bool paged = !std::strcmp(tab.label(0), "Page");
        if (paged) { tab.store(); tab.pick(0, 0); }
        while (k < tab.count() && std::strcmp(tab.label(k), "Auto-stack")) ++k;
        while (a < tab.count() && std::strcmp(tab.label(a), "Inventory auto-sort")) ++a;
        assert(k < tab.count() && a < tab.count() && k == a + 1);
        assert(!settings::get_bool(Key::AutoStack) && !tab.cur[k]);
        assert(std::strlen(settings::row(Key::AutoStack).note) < 160 && std::strstr(settings::row(Key::AutoStack).note, "Experimental"));
        tab.cur[k] = 1;
        tab.commit(nullptr);
        tab.accept();
        assert(settings::get_bool(Key::AutoStack) && settings::save());
        settings::load(argv[1]);
        assert(settings::get_bool(Key::AutoStack));
        std::ofstream(std::filesystem::path(argv[1]) / "mods.ini") << "auto_stack = off\n";
        settings::load(argv[1]);
        assert(!settings::get_bool(Key::AutoStack));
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

    // Paging: 11 rows fit without a Page row; with Box tabs on (2 more rows) 13 rows page at 12 per page and every row is reachable.
    {
        tab.open(nullptr);
        assert(std::strcmp(tab.label(0), "Page") && tab.count() <= 13);
        int bt = 0;
        while (std::strcmp(tab.label(bt), "Box tabs")) ++bt;
        tab.cur[bt] = 1;
        tab.store();
        options_detail::pick_keep(tab, bt, 1);
        assert(!std::strcmp(tab.label(0), "Page") && tab.count() <= 13);
        const int pages = tab.shape(0).hi + 1;
        assert(pages == 2);
        int seen = 0;
        for (int p = 0; p < pages; ++p) { tab.store(); tab.pick(0, p); assert(tab.count() <= 13); seen += tab.count() - 1; }
        assert(seen == 13);
        assert(find("Finish crafting now") >= 0 && find("Auto-stack") >= 0 && find("Building time skip") >= 0);
        tab.revert();
        tab.open(nullptr);
    }

    // Mods: settings only; the cheats have their own tab (owner, 2026-12-19).
    tab.open(nullptr);
    assert(find("Cheats") < 0 && find("Cheat: Add coins") < 0);
    assert(find("Box tab pages") < 0);   // Box tabs off by default
    {   // owner, 2026-12-19: a switch with one value is one slider, Off first (no "strength" / "reach" rows)
        assert(find("Jump momentum strength") < 0 && find("Camera aim reach") < 0);
        const int jump = find("Jump momentum"), aim = find("Camera aim");
        assert(jump >= 0 && aim >= 0 && tab.shape(jump).choices == 0 && tab.shape(jump).use == Use::Value);
        auto at = [&](int k, int pos) { char b[32]; return std::string(tab.value_text(k, pos, b, sizeof b)); };
        assert(tab.shape(jump).hi == 4 && at(jump, 0) == "Off" && at(jump, 1) == "25%" && at(jump, 4) == "100%");
        assert(tab.shape(aim).hi == 5 && at(aim, 0) == "Off" && at(aim, 1) == "Game's own reach" && at(aim, 2) == "+1 cell" &&
               at(aim, 5) == "+4 cells");
        assert(tab.cur[jump] == 4 && tab.def(jump) == 4 && tab.cur[aim] == 1 && tab.def(aim) == 1);   // on, 100 %; on, reach 0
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
    assert(options_detail::pick_keep(ch, 0, 1) == 0 && ch.count() == 6);       // cursor stays on Cheats, 4 cheats appear below
    assert(!std::strcmp(ch.label(5), "Item editor"));
    const int water = find_in(ch, "Cheat: Water Gun area"), coins = find_in(ch, "Cheat: Add coins");
    assert(coins == 1 && water >= 0 && ch.shape(coins).use == Use::Value);       // a slider (owner, 2026-12-19)
    assert(value_in(ch, coins) == "None" && value_in(ch, water) == "Game's own");
    {   // Water Gun area: a slider (owner, 2026-12-19), set when the screen commits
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
        assert(cheats == 4);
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
        assert(ch.count() == 6 && !ch.changed());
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
}
